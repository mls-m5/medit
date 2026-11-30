#include "lspplugin.h"
#include "core/context.h"
#include "core/coreenvironment.h"
#include "core/ijobqueue.h"
#include "core/logtype.h"
#include "core/meditlog.h"
#include "core/plugins.h"
#include "core/profiler.h"
#include "files/project.h"
#include "lsp/clientnotifications.h"
#include "lsp/lspclient.h"
#include "lsp/requests.h"
#include "lsp/servernotifications.h"
#include "lspconfiguration.h"
#include "script/ienvironment.h"
#include "script/searchresults.h"
#include "script/standardcommands.h"
#include "syntax/basichighligting.h"
#include "syntax/palette.h"
#include "text/changes.h"
#include "text/cursorrangeops.h"
#include "text/utf8caseconversion.h"
#include "views/editor.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>

// TODO: Tidy up this file

namespace {

std::string pathToUri(std::filesystem::path path) {
    if (path.empty()) {
        path = "/tmp/tmp.txt";
    }
    return "file://" + std::filesystem::absolute(path).string();
}

char fromHex(char c) {
    if (c >= '0' && c < '9') {
        return c - '0';
    }
    return std::tolower(c) - 'a' + 10;
}

std::filesystem::path uriToPath(lsp::URI uri) {
    if (uri.rfind("file://", 0) != 0) {
        return "invalid uri";
    }

    auto path = uri.substr(7);

    for (size_t i = 2; i < path.size(); ++i) {
        auto c = path.at(i - 2);
        if (c == '%') {
            char a = fromHex(path.at(i - 1));
            char b = fromHex(path.at(i));

            char newChar = (a << '\4') + b;

            auto replacement = std::string{};
            replacement.push_back(newChar);
            path.replace(i - 2, 3, replacement);
            i -= 2;
        }
    }

    return path;
}

/// @param offest   of the input is offsetted by 1 character and need sto be
/// adjusted for
Position toMeditPosition(lsp::Position pos, bool offset = false) {
    return Position(pos.character - 1 * offset, pos.line - 1 * offset);
}

[[maybe_unused]] CursorRange toMeditRange(Buffer &b,
                                          lsp::Range range,
                                          bool offset = false) {
    return CursorRange{b,
                       toMeditPosition(range.start, offset),
                       toMeditPosition(range.end, offset)};
}

lsp::Position meditCursorToPosition(Cursor cursor) {
    auto pos = lsp::Position{};
    pos.line = cursor.y();      // + 1;
    pos.character = cursor.x(); // + 1;
    return pos;
}

Position clangPositionToMeditPosition(lsp::Position pos) {
    return Position(pos.character, pos.line);
}

} // namespace

using namespace lsp;

LspPlugin::Instance::Instance(LspConfiguration c, LspPlugin *parent)
    : config{std::move(c)} {

    client = std::make_unique<LspClient>(config.command);

    // Whether the server started: the first answer only. The server may also
    // end later (killed with medit by Ctrl+C), long after this constructor:
    // shared, so that it outlives it, and set once.
    struct Initialized {
        std::promise<bool> promise;
        std::once_flag once;

        void settle(bool value) {
            std::call_once(once, [&] { promise.set_value(value); });
        }
    };
    auto initialized = std::make_shared<Initialized>();
    auto initializedFuture = initialized->promise.get_future();

    auto rootPath = parent->_core->project().settings().root;
    auto rootUri = pathToUri(rootPath);

    client->request(
        InitializeParams{.workspaceFolders = {WorkspaceFolder{
                             .uri = rootUri, .name = rootPath.stem()}}},
        [initialized](const nlohmann::json &) { initialized->settle(true); },
        [initialized](auto &&j) {
            std::cerr << "error\n";
            std::cerr << j << "\n";
            initialized->settle(false);
        });

    client->unexpectedShutdownCallback(
        [initialized] { initialized->settle(false); });

    /// Todo: If the instance is created some time after the project is created
    /// the old files will not be tracked. Make sure to feed in all the old
    /// files into the instance once started
    client->subscribe(
        std::function{[this, parent](const PublishDiagnosticsParams &params) {
            auto bufferDiagnostics = std::vector<Diagnostics::Diagnostic>{};

            for (auto &item : params.diagnostics) {
                bufferDiagnostics.push_back(Diagnostics::Diagnostic{
                    .source = "clangd",
                    //                        "lsp-" +
                    //                        item.source, // item.source, could
                    //                        not get this to work
                    .message = item.message,
                    .range = {toMeditPosition(item.range.start, false),
                              toMeditPosition(item.range.end, false)},
                });
            }

            parent->_core->context().guiQueue().addTask(
                [this,
                 parent,
                 path = uriToPath(params.uri),
                 bufferDiagnostics] {
                    parent->_core->files().publishDiagnostics(
                        path, "clangd", bufferDiagnostics);
                });
        }});

    client->subscribe(std::function{[](const ShowMessageParams &params) {
        log(Channel::lsp) << params.message;
    }});

    client->callback([](auto j) {
        std::cerr << "Unhandled callback\n";
        std::cerr << std::setw(4) << j << "\n";
    });

    if (!initializedFuture.get()) {
        throw std::runtime_error{"Failed to initialize lsp plugin"};
    }
    client->notify("initialized", nlohmann::json{});
}

LspPlugin::LspPlugin(CoreEnvironment *core)
    : _core{core} {

    _core->files().subscribeToBufferEvents(
        [this](BufferEvent e) { bufferEvent(e); }, nullptr, this);
}

LspPlugin::~LspPlugin() {
    _core->files().unsubscribeToBufferEvents(this);
    auto futures = std::vector<std::future<void>>{};

    for (auto &instance : _instances) {
        futures.push_back(instance->client->shutdown());
    }

    for (auto &f : futures) {
        f.get();
    }
}

void LspPlugin::bufferEvent(BufferEvent &event) {
    auto ins = instance(event.path);
    if (!ins) {
        return;
    }

    auto client = ins->client.get();
    auto &config = ins->config;

    if (event.type == BufferEvent::Open) {
        if (!config.isFileSupported) {
            return;
        }
        if (!config.isFileSupported(event.buffer->path())) {
            return;
        }

        auto content = event.buffer->text();

        auto params = DidOpenTextDocumentParams{
            .textDocument =
                TextDocumentItem{
                    .uri = pathToUri(event.path),
                    .languageId = "cpp",
                    .version = event.buffer->history().revision(),
                    .text = content,
                },
        };

        client->notify(params);
        requestSemanticsToken(event.buffer, *ins);
    }
    if (event.type == BufferEvent::Close) {
        if (!config.isFileSupported(event.path)) {
            return;
        }

        auto params = DidCloseTextDocumentParams{
            .textDocument =
                {
                    .uri = pathToUri(event.path),
                },
        };

        client->notify(params);
    }
}

void LspPlugin::registerPlugin(CoreEnvironment &core, Plugins &plugins) {
    auto lsp = std::make_shared<LspPlugin>(&core);
    plugins.createPlugin<LspNavigation>(lsp);
    plugins.createPlugin<LspHighlight>(lsp);
    plugins.createPlugin<LspComplete>(lsp);
    plugins.createPlugin<LspRename>(lsp);

    StandardCommands::get().addCommand(
        "lsp state info",
        [lsp = lsp.get()](std::shared_ptr<IEnvironment> env) {
            if (auto instance = lsp->instance(env->editor().path())) {
                std::cout << instance->config.command << std::endl;
            }
            else {
                std::cout << "no diagnostics for " << env->editor().path()
                          << std::endl;
            }
        },
        lsp.get());
}

LspPlugin::Instance *LspPlugin::createInstance(std::filesystem::path path) {
    if (_core->project().settings().root.empty()) {
        return nullptr;
    }
    auto error = std::string{};
    const auto &settings = _core->project().settings();
    auto config = LspConfiguration::getConfiguration(
        path, settings.vars().expandPath("${BUILD_DIR}", settings.root, error));
    if (!config) {
        _unsupportedExtensions.push_back(path.extension());
        return nullptr;
    }

    // A server that could not start is not tried again for every buffer
    // event and request; that would log the error and wait each time.
    const auto command = config->command;
    // Its extensions are then skipped before looking for a configuration,
    // which can log too.
    if (std::find(_failedCommands.begin(), _failedCommands.end(), command) !=
        _failedCommands.end()) {
        _unsupportedExtensions.push_back(path.extension());
        return nullptr;
    }

    try {
        _instances.push_back(
            std::make_unique<Instance>(std::move(*config), this));
        return _instances.back().get();
    }
    catch (std::runtime_error &e) {
        _failedCommands.push_back(command);
        _unsupportedExtensions.push_back(path.extension());
        logError("Could not start the language server '",
                 command,
                 "' (",
                 e.what(),
                 "); it is not tried again until medit restarts");
        return nullptr;
    }
}

void LspPlugin::handleSemanticsTokens(std::shared_ptr<Buffer> buffer,
                                      std::vector<long> data) {
    auto duration = ProfileDuration{};

    struct Item {
        long *data = {};

        /// at index 5*i - deltaLine: token line number, relative to the
        /// previous
        ///    token
        long deltaLine = data[0];

        /// at index 5*i+1 - deltaStart: token start character, relative to the
        ///    previous token (relative to 0 or the previous token’s start if
        ///    they are on the same line)
        long deltaStart = data[1];

        /// at index 5*i+2 - length: the length of the token.
        long length = data[2];

        /// at index 5*i+3 - tokenType: will be looked up in
        ///    SemanticTokensLegend.tokenTypes. We currently ask that tokenType
        ///    < 65536.
        long tokenType = data[3];

        /// at index 5*i+4 - tokenModifiers: each set bit will be looked up in
        ///    SemanticTokensLegend.tokenModifiers
        long tokenModifiers = data[4];
    };

    //    format(all(*buffer), IPalette::standard);

    BasicHighlighting::highlightStatic(*buffer);

    Cursor cur = buffer->begin();

    static std::unordered_map<lsp::SemanticTokenTypes, Palette::BasicPalette>
        translation = {
            {SemanticTokenTypes::Type, Palette::type},
            {SemanticTokenTypes::Class, Palette::type},
            {SemanticTokenTypes::Enum, Palette::type},
            {SemanticTokenTypes::Interface, Palette::type},
            {SemanticTokenTypes::Struct, Palette::type},
            {SemanticTokenTypes::TypeParameter, Palette::type},
            {SemanticTokenTypes::Parameter, Palette::identifier},
            {SemanticTokenTypes::Variable, Palette::identifier},
            {SemanticTokenTypes::Property, Palette::identifier},
            {SemanticTokenTypes::EnumMember, Palette::identifier},
            {SemanticTokenTypes::Event, Palette::identifier},
            {SemanticTokenTypes::Function, Palette::identifier},
            {SemanticTokenTypes::Method, Palette::identifier},
            {SemanticTokenTypes::Macro, Palette::comment},
            {SemanticTokenTypes::Keyword, Palette::identifier},
            {SemanticTokenTypes::Modifier, Palette::statement},
            {SemanticTokenTypes::Comment, Palette::standard},
            {SemanticTokenTypes::String, Palette::string},
            {SemanticTokenTypes::Number, Palette::constant},
            {SemanticTokenTypes::Regexp, Palette::standard},
            {SemanticTokenTypes::Operator, Palette::standard},
        };

    auto translate = [](SemanticTokenTypes t) {
        if (auto f = translation.find(t); f != translation.end()) {
            return f->second;
        }
        return Palette::standard;
    };

    for (size_t i = 0; i < data.size(); i += 5) {
        auto item = Item{data.data() + i};

        cur.y(cur.y() + item.deltaLine);
        if (item.deltaLine) {
            cur.x(item.deltaStart);
        }
        else {
            cur.x(item.deltaStart + cur.x());
        }

        Cursor end = cur;
        end.x(cur.x() + item.length);

        format({cur, end},
               translate(static_cast<SemanticTokenTypes>(item.tokenType)));
    }

    //    buffer->emitChangeSignal();
}

void LspPlugin::requestSemanticsToken(std::shared_ptr<Buffer> buffer,
                                      Instance &instance) {
    auto duration = ProfileDuration{};
    auto params = SemanticTokensParams{};
    params.textDocument.uri = pathToUri(buffer->path());

    instance.client->request(
        params,
        [this, buffer](SemanticTokens data) {
            _core->context().guiQueue().addTask([buffer, data, this] {
                handleSemanticsTokens(buffer, data.data);
            });
        },
        [this](auto &&json) {
            auto error = ResponseError{};
            from_json(json, error);
            //            std::cerr << json << std::endl; //

            auto ss = std::ostringstream{};
            ss << "Lsp error: " << getErrorCodeName(error.code) << ": ";
            ss << error.message << std::endl;
            log(Channel::lsp, LogLevel::error) << ss.str();
        });
}

bool LspPlugin::updateBuffer(Buffer &buffer) {
    // TODO: Only update buffers with changed revision
    auto duration = ProfileDuration{};

    auto i = instance(buffer.path());
    if (!i) {
        return false;
    }

    auto &oldVersion = _bufferVersions[buffer.path().string()];

    if (oldVersion == buffer.history().revision()) {
        return true;
    }

    oldVersion = buffer.history().revision();

    auto params = DidChangeTextDocumentParams{};
    params.textDocument.uri = pathToUri(buffer.path());
    params.textDocument.version = buffer.history().revision();
    params.contentChanges.push_back(TextDocumentContentChangeEvent{
        .text = buffer.text(), // TODO: Only do partial updates
    });

    i->client->notify(params);

    requestSemanticsToken(buffer.shared_from_this(), *i);

    return true;
}

void LspComplete::list(std::shared_ptr<IEnvironment> scope,
                       CompleteCallbackT callback) {
    auto client = _lsp->client(scope->editor().buffer().path());

    if (!client) {
        callback({});
        return;
    }

    auto params = CompletionParams{};
    auto &editor = scope->editor();
    params.textDocument.uri = pathToUri(editor.path());
    auto cursor = editor.cursor();
    params.position.line = cursor.y(); // + 1;
    params.position.character = cursor.x() + 1;

    _lsp->updateBuffer(scope->editor().buffer());

    client->request(params, [callback](lsp::CompletionList result) {
        auto ret = CompletionList{};
        for (auto &item : result.items) {

            auto range = TextEdit::Range{
                .begin = ::Position(item.textEdit.range.start.character - 1,
                                    item.textEdit.range.start.line - 1),
                .end = ::Position(item.textEdit.range.end.character - 1,
                                  item.textEdit.range.end.line - 1),
            };

            ret.push_back(ICompletionSource::CompletionItem{
                .name = item.label, // TODO: Redo this class
                .description = item.detail,
                .filterText = item.filterText,
                .lowerCaseText = toLower(item.filterText),
                .edit =
                    {
                        .range = range,
                        .text = item.textEdit.newText,
                    },
            });
        }
        callback(std::move(ret));
    });
}

bool LspComplete::shouldComplete(std::shared_ptr<IEnvironment> env) {
    return static_cast<bool>(_lsp->instance(env->editor().path()));
}

bool LspHighlight::highlight(Buffer &buffer) {
    return _lsp->updateBuffer(buffer);
}

bool LspNavigation::gotoSymbol(std::shared_ptr<IEnvironment> env) {

    auto i = _lsp->instance(env->editor().path());
    if (!i) {
        return false;
    }

    auto params = TypeDefinitionParams{};
    params.textDocument.uri = pathToUri(env->editor().buffer().path());
    params.position = meditCursorToPosition(env->editor().cursor());
    i->client->request(params, [env](const std::vector<Location> &locations) {
        if (locations.empty()) {
            return;
        }

        env->context().guiQueue().addTask([env, locations] {
            auto pos =
                clangPositionToMeditPosition(locations.front().range.start);

            env->standardCommands().open(
                env->shared_from_this(),
                uriToPath(locations.front().uri).string(),
                pos.x(),
                pos.y());
        });
    });
    return true;
}

bool LspNavigation::findReferences(std::shared_ptr<IEnvironment> env) {
    auto i = _lsp->instance(env->editor().path());
    if (!i) {
        return false;
    }
    auto params = ReferenceParams{};
    params.textDocument.uri = pathToUri(env->editor().buffer().path());
    params.position = meditCursorToPosition(env->editor().cursor());
    params.context.includeDeclaration = true;
    const auto word = wordUnderCursor(env->editor());
    i->client->request(params, [env, word](const std::vector<Location> &list) {
        env->context().guiQueue().addTask([env, word, list] {
            auto results = std::vector<SearchResult>{};
            for (auto &location : list) {
                auto result = SearchResult{};
                result.path = uriToPath(location.uri);
                const auto begin =
                    clangPositionToMeditPosition(location.range.start);
                const auto end =
                    clangPositionToMeditPosition(location.range.end);
                result.line = begin.y();
                result.begin = begin.x();
                result.end = end.y() == begin.y() ? end.x() : begin.x();
                result.text = lineText(*env, result.path, result.line);
                results.push_back(std::move(result));
            }
            std::stable_sort(
                results.begin(), results.end(), [](auto &a, auto &b) {
                    return std::tie(a.path, a.line, a.begin) <
                           std::tie(b.path, b.line, b.begin);
                });
            const auto count = results.size();
            showResults(env,
                        "References: " + word,
                        std::to_string(count) + " references to " + word,
                        std::move(results),
                        env->project().settings().root);
        });
    });
    return true;
}

bool LspRename::doesSupportPrepapre() {
    // TODO: Depend on servercapabilities in the future
    return true;
}

bool LspRename::prepare(std::shared_ptr<IEnvironment> env,
                        std::function<void(PrepareCallbackArgs)> callback) {
    auto instance = _lsp->instance(env->editor().path());

    if (!instance) {
        return false;
    }

    auto params = PrepareRenameParams{};
    params.textDocument.uri = pathToUri(env->editor().buffer().path());
    params.position = meditCursorToPosition(env->editor().cursor());

    instance->client->request(
        params,
        [env, callback](const Range &range) {
            env->context().guiQueue().addTask([env, range, callback] {
                auto args = IRename::PrepareCallbackArgs{
                    toMeditPosition(range.start), toMeditPosition(range.end)};
                callback(args);
            });
        },
        [env, callback](const auto &j) {
            env->context().guiQueue().addTask([env, callback] {
                //            std::cout << "error: " << j << std::endl; //
                auto args = IRename::PrepareCallbackArgs{};
                callback(args);
            });
        });

    return true;
}

bool LspRename::rename(std::shared_ptr<IEnvironment> env,
                       RenameArgs args,
                       std::function<void(const Changes &)> callback) {

    auto instance = _lsp->instance(env->editor().path());

    if (!instance) {
        return false;
    }

    auto client = instance->client.get();

    auto params = RenameParams{};
    params.textDocument.uri = pathToUri(env->editor().buffer().path());
    params.position = meditCursorToPosition(env->editor().cursor());
    params.newName = args.newName;

    client->request(params, [env, callback](const WorkspaceEdit &edits) {
        if (edits.changes.empty()) {
            return;
        }

        auto changes = Changes{};

        for (auto &file : edits.changes) {
            auto fileChanges = decltype(Changes::FileChanges::changes){};

            for (auto &lspChange : file.second) {
                auto change = Changes::Change{};
                change.begin = toMeditPosition(lspChange.range.start);
                change.end = toMeditPosition(lspChange.range.end);
                change.newText = lspChange.newText;

                fileChanges.push_back(change);
            }
            changes.changes.emplace_back(Changes::FileChanges{
                .file = std::filesystem::relative(
                    uriToPath(file.first), env->project().settings().root),
                .changes = std::move(fileChanges),
            });
        }

        env->context().guiQueue().addTask([env,
                                           changes = std::move(changes),
                                           callback] { callback(changes); });
    });
    return true;
}
