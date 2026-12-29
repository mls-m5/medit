#include "lspplugin.h"
#include "core/context.h"
#include "core/coreenvironment.h"
#include "core/ijobqueue.h"
#include "core/itimer.h"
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
#include "syntax/palette.h"
#include "text/changes.h"
#include "text/cursorrangeops.h"
#include "text/utf8caseconversion.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <algorithm>
#include <cctype>
#include <chrono>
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

DiagnosticType diagnosticType(lsp::DiagnosticSeverity severity) {
    switch (severity) {
    case lsp::DiagnosticSeverity::Warning:
        return DiagnosticType::Warning;
    case lsp::DiagnosticSeverity::Information:
    case lsp::DiagnosticSeverity::Hint:
        return DiagnosticType::Note;
    default:
        return DiagnosticType::Error;
    }
}

/// What the client can take, beyond medit's defaults in InitializeParams.
/// Positions in characters (UTF-32), as medit counts them.
void addCapabilities(nlohmann::json &params) {
    auto &capabilities = params["capabilities"];
    capabilities["general"]["positionEncodings"] = {"utf-32"};
    auto &text = capabilities["textDocument"];
    text["publishDiagnostics"]["relatedInformation"] = false;
    text["hover"]["contentFormat"] = {"markdown", "plaintext"};
    text["signatureHelp"]["signatureInformation"]["parameterInformation"]
        ["labelOffsetSupport"] = true;
    text["definition"]["linkSupport"] = false;
    text["semanticTokens"]["requests"]["full"] = true;
    text["semanticTokens"]["formats"] = {"relative"};
    text["semanticTokens"]["tokenTypes"] = {
        "namespace",  "type",          "class",     "enum",     "interface",
        "struct",     "typeParameter", "parameter", "variable", "property",
        "enumMember", "event",         "function",  "method",   "macro",
        "keyword",    "modifier",      "comment",   "string",   "number",
        "regexp",     "operator",      "decorator"};
    text["semanticTokens"]["tokenModifiers"] = nlohmann::json::array();
}

/// The colour of a semantic token's type (its name in the server's legend);
/// standard for those left to the static highlighting (variables, operators)
FormatType semanticFormat(std::string_view type) {
    for (auto name : {"type",
                      "class",
                      "enum",
                      "interface",
                      "struct",
                      "typeParameter",
                      "concept"}) {
        if (type == name) {
            return Palette::type;
        }
    }
    if (type == "function" || type == "method") {
        return Palette::identifier;
    }
    if (type == "keyword" || type == "modifier") {
        return Palette::statement;
    }
    if (type == "macro") {
        return Palette::preprocessor;
    }
    if (type == "comment") {
        return Palette::comment;
    }
    if (type == "string") {
        return Palette::string;
    }
    if (type == "number") {
        return Palette::constant;
    }
    return Palette::standard;
}

/// The highlighting under the semantic tokens: what the file would have
/// without a language server, from the first of the other highlighting
/// plugins that takes it (as Files::updateHighlighting chooses)
void staticHighlighting(CoreEnvironment &core, Buffer &buffer) {
    for (auto &highlight : core.plugins().get<IHighlight>()) {
        if (dynamic_cast<LspHighlight *>(highlight.get())) {
            continue;
        }
        if (highlight->highlight(buffer)) {
            return;
        }
    }
}

/// A snippet's text without its fields' markers ($1, ${2:name}, $0)
std::string withoutSnippetFields(std::string_view snippet) {
    auto ret = std::string{};
    for (size_t i = 0; i < snippet.size(); ++i) {
        const auto c = snippet[i];
        if (c == '\\' && i + 1 < snippet.size()) {
            ret.push_back(snippet[++i]);
            continue;
        }
        if (c != '$' || i + 1 >= snippet.size()) {
            ret.push_back(c);
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(snippet[i + 1]))) {
            while (i + 1 < snippet.size() &&
                   std::isdigit(static_cast<unsigned char>(snippet[i + 1]))) {
                ++i;
            }
            continue;
        }
        if (snippet[i + 1] == '{') {
            // ${1:text} is text, ${1} nothing
            auto colon = snippet.find(':', i);
            auto end = snippet.find('}', i);
            if (end == std::string_view::npos) {
                ret.push_back(c);
                continue;
            }
            if (colon != std::string_view::npos && colon < end) {
                ret += snippet.substr(colon + 1, end - colon - 1);
            }
            i = end;
            continue;
        }
        ret.push_back(c);
    }
    return ret;
}

std::string stringMember(const nlohmann::json &json, const char *name) {
    if (auto it = json.find(name); it != json.end() && it->is_string()) {
        return it->get<std::string>();
    }
    return {};
}

/// Hover contents (MarkupContent, a MarkedString or a list of them) as text
std::string markupText(const nlohmann::json &contents) {
    if (contents.is_string()) {
        return contents.get<std::string>();
    }
    if (contents.is_array()) {
        auto ret = std::string{};
        for (auto &part : contents) {
            if (!ret.empty()) {
                ret += "\n\n";
            }
            ret += markupText(part);
        }
        return ret;
    }
    if (contents.is_object()) {
        auto value = stringMember(contents, "value");
        if (contents.contains("language")) {
            return "```\n" + value + "\n```"; // A MarkedString: code
        }
        return value;
    }
    return {};
}

/// Markdown as the lines of a note: code blocks as they are, the text
/// between them wrapped to `width` and dimmed, one blank line at most
std::vector<FString> markdownLines(std::string_view markdown, size_t width) {
    auto ret = std::vector<FString>{};
    auto code = false;
    auto blank = false;
    auto add = [&](std::string text, FormatType format) {
        if (text.empty()) {
            blank = !ret.empty();
            return;
        }
        if (blank) {
            ret.emplace_back();
            blank = false;
        }
        ret.push_back(FString{text, format});
    };
    while (!markdown.empty()) {
        const auto end = markdown.find('\n');
        auto line = std::string{markdown.substr(0, end)};
        markdown = end == std::string_view::npos ? std::string_view{}
                                                 : markdown.substr(end + 1);
        if (line.starts_with("```")) {
            code = !code;
            continue;
        }
        if (code) {
            add(line, Palette::standard);
            continue;
        }
        // Words to the width; `code` marks left as they are
        auto rest = std::string_view{line};
        auto current = std::string{};
        while (!rest.empty()) {
            const auto space = rest.find(' ');
            const auto word = rest.substr(0, space);
            rest = space == std::string_view::npos ? std::string_view{}
                                                   : rest.substr(space + 1);
            if (!current.empty() && current.size() + 1 + word.size() > width) {
                add(current, Palette::comment);
                current.clear();
            }
            if (!current.empty()) {
                current += ' ';
            }
            current += word;
        }
        add(current, Palette::comment);
    }
    return ret;
}

/// The byte offset of an LSP position (line, character in UTF-32) in `text`
size_t offsetOf(std::string_view text, size_t line, size_t character) {
    auto offset = size_t{0};
    for (size_t i = 0; i < line && offset < text.size(); ++i) {
        const auto end = text.find('\n', offset);
        offset = end == std::string_view::npos ? text.size() : end + 1;
    }
    for (size_t i = 0;
         i < character && offset < text.size() && text[offset] != '\n';
         ++i) {
        ++offset;
        while (offset < text.size() &&
               (static_cast<unsigned char>(text[offset]) & 0xC0) == 0x80) {
            ++offset; // The rest of the character's bytes
        }
    }
    return offset;
}

/// `text` with a list of TextEdits applied (as textDocument/formatting
/// gives them: not overlapping, positions in the original text)
std::string applyEdits(std::string text, const nlohmann::json &edits) {
    struct Edit {
        size_t begin;
        size_t end;
        std::string newText;
    };
    auto list = std::vector<Edit>{};
    for (auto &edit : edits) {
        if (!edit.is_object() || !edit.contains("range")) {
            continue;
        }
        auto &range = edit["range"];
        auto position = [&](const char *name) {
            auto &at = range[name];
            return offsetOf(
                text, at.value("line", 0), at.value("character", 0));
        };
        list.push_back({position("start"),
                        position("end"),
                        stringMember(edit, "newText")});
    }
    // From the end, so the offsets before stay right
    std::stable_sort(list.begin(), list.end(), [](auto &a, auto &b) {
        return a.begin > b.begin;
    });
    for (auto &edit : list) {
        if (edit.begin <= edit.end && edit.end <= text.size()) {
            text.replace(edit.begin, edit.end - edit.begin, edit.newText);
        }
    }
    return text;
}

nlohmann::json positionParams(Editor &editor) {
    const auto cursor = editor.cursor();
    return {
        {"textDocument", {{"uri", pathToUri(editor.path())}}},
        {"position", {{"line", cursor.y()}, {"character", cursor.x()}}},
    };
}

} // namespace

using namespace lsp;

LspPlugin::Instance::Instance(LspConfiguration c, LspPlugin *parent)
    : config{std::move(c)} {

    // A process is waited for (whether it started is known from its first
    // answer); a server given by the page answers later, on the same thread.
    const auto waits = !config.connect;
#ifdef __EMSCRIPTEN__
    client = config.connect();
#else
    client = config.connect ? config.connect()
                            : std::make_unique<LspClient>(config.command);
#endif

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

    auto params = nlohmann::json(
        InitializeParams{.workspaceFolders = {WorkspaceFolder{
                             .uri = rootUri, .name = rootPath.stem()}}});
    addCapabilities(params);
    client->request(
        InitializeParams::method,
        params,
        [this, initialized, waits, parent](const nlohmann::json &message) {
            if (auto result = message.find("result");
                result != message.end() && result->is_object() &&
                result->contains("capabilities")) {
                capabilities = (*result)["capabilities"];
                // medit counts characters (utf-32), and asks for that; a
                // server that cannot answers in utf-16, where characters
                // outside the BMP take two columns
                auto encoding = std::string{"utf-16"};
                if (auto found = capabilities.find("positionEncoding");
                    found != capabilities.end() && found->is_string()) {
                    encoding = found->get<std::string>();
                }
                if (encoding != "utf-32") {
                    log(Channel::lsp, LogLevel::warning)
                        << config.name
                        << ": positions in utf-16, columns after characters "
                           "such as emoji may be off";
                }
                auto legend = nlohmann::json::array();
                if (auto tokens = capabilities.find("semanticTokensProvider");
                    tokens != capabilities.end() && tokens->is_object() &&
                    tokens->contains("legend") &&
                    (*tokens)["legend"].is_object()) {
                    legend = (*tokens)["legend"].value("tokenTypes", legend);
                }
                for (auto &type : legend) {
                    tokenTypes.push_back(type.is_string()
                                             ? type.get<std::string>()
                                             : std::string{});
                }
            }
            initialized->settle(true);
            if (!waits) {
                client->notify("initialized", nlohmann::json::object());
                // The files opened meanwhile get their semantic tokens
                parent->_core->context().guiQueue().addTask([this, parent] {
                    for (auto &buffer : parent->_core->files().buffers()) {
                        if (config.isFileSupported(buffer->path())) {
                            parent->requestSemanticsToken(buffer, *this);
                        }
                    }
                });
            }
        },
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
                    .type = diagnosticType(item.severity),
                    .source = config.name,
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
                        path, config.name, bufferDiagnostics);
                });
        }});

    client->subscribe(std::function{[](const ShowMessageParams &params) {
        log(Channel::lsp) << params.message;
    }});

    client->callback([](auto j) {
        std::cerr << "Unhandled callback\n";
        std::cerr << std::setw(4) << j << "\n";
    });

    if (!waits) {
        return; // Its answer comes later; requests go to it meanwhile
    }
    if (!initializedFuture.get()) {
        throw std::runtime_error{"Failed to initialize lsp plugin"};
    }
    client->notify("initialized", nlohmann::json{});
}

std::string LspPlugin::Instance::triggerCharacters(
    std::string_view provider) const {
    auto ret = std::string{};
    if (auto it = capabilities.find(provider);
        it != capabilities.end() && it->is_object()) {
        for (auto &c :
             it->value("triggerCharacters", nlohmann::json::array())) {
            if (c.is_string()) {
                ret += c.get<std::string>();
            }
        }
    }
    return ret;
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
        // A page's server cannot answer while this waits (the same thread)
        if (!instance->config.connect) {
            futures.push_back(instance->client->shutdown());
        }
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
                    .languageId = config.languageId,
                    .version = event.buffer->history().revision(),
                    .text = content,
                },
        };

        client->notify(params);
        _bufferVersions[event.buffer->path().string()] =
            event.buffer->history().revision();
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
        _bufferVersions.erase(event.path.string());
        _semanticColoured.erase(event.path.string());
        if (auto timer = _semanticTimers.find(event.path.string());
            timer != _semanticTimers.end()) {
            _core->context().timer().cancel(timer->second);
            _semanticTimers.erase(timer);
        }
    }
}

void LspPlugin::registerPlugin(CoreEnvironment &core, Plugins &plugins) {
    auto lsp = std::make_shared<LspPlugin>(&core);
    plugins.createPlugin<LspNavigation>(lsp);
    plugins.createPlugin<LspHighlight>(lsp);
    plugins.createPlugin<LspComplete>(lsp);
    plugins.createPlugin<LspRename>(lsp);

    StandardCommands::get().addCommand(
        "hover",
        [lsp = lsp.get()](std::shared_ptr<IEnvironment> env) {
            lsp->hover(env);
        },
        lsp.get());
    StandardCommands::get().addCommand(
        "signature_help",
        [lsp = lsp.get()](std::shared_ptr<IEnvironment> env) {
            lsp->signatureHelp(env);
        },
        lsp.get());
    StandardCommands::get().addCommand(
        "format_document",
        [lsp = lsp.get()](std::shared_ptr<IEnvironment> env) {
            lsp->formatDocument(env);
        },
        lsp.get());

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

void LspPlugin::hover(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();
    auto *i = instance(editor.path());
    if (!i) {
        env->statusMessage(FString{"no language server for this file"});
        return;
    }
    updateBuffer(editor.buffer());
    const auto ticket = env->mainWindow().infoTicket();
    const auto width =
        std::max<size_t>(20, std::min<size_t>(editor.width(), 84) - 6);
    i->client->request(
        "textDocument/hover",
        positionParams(editor),
        [env, ticket, width](const nlohmann::json &message) {
            auto result = message.value("result", nlohmann::json{});
            auto text = result.is_object() && result.contains("contents")
                            ? markupText(result["contents"])
                            : std::string{};
            env->context().guiQueue().addTask([env, ticket, width, text] {
                auto &window = env->mainWindow();
                if (window.infoTicket() != ticket) {
                    return; // Hidden meanwhile
                }
                auto lines = markdownLines(text, width);
                if (lines.empty()) {
                    env->statusMessage(FString{"nothing known about this"});
                    return;
                }
                window.showInfo(MainWindow::InfoKind::Hover, std::move(lines));
            });
        },
        [](const nlohmann::json) {});
}

void LspPlugin::signatureHelp(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();
    auto *i = instance(editor.path());
    if (!i || !i->capabilities.contains("signatureHelpProvider")) {
        return;
    }
    updateBuffer(editor.buffer());
    const auto ticket = env->mainWindow().infoTicket();
    i->client->request(
        "textDocument/signatureHelp",
        positionParams(editor),
        [env, ticket](const nlohmann::json &message) {
            auto result = message.value("result", nlohmann::json{});
            auto signatures =
                result.is_object()
                    ? result.value("signatures", nlohmann::json::array())
                    : nlohmann::json::array();
            auto lines = std::vector<FString>{};
            if (signatures.is_array() && !signatures.empty()) {
                const auto active = std::min<size_t>(
                    result.value("activeSignature", 0), signatures.size() - 1);
                auto &signature = signatures[active];
                const auto label = stringMember(signature, "label");
                const auto parameter = signature.value(
                    "activeParameter", result.value("activeParameter", -1));
                auto parameters =
                    signature.value("parameters", nlohmann::json::array());
                // The active parameter: offsets in the label, or its text
                auto begin = std::string::npos;
                auto end = std::string::npos;
                if (parameter >= 0 && parameters.is_array() &&
                    static_cast<size_t>(parameter) < parameters.size()) {
                    auto &name = parameters[parameter]["label"];
                    if (name.is_array() && name.size() == 2) {
                        begin = name[0].get<size_t>();
                        end = name[1].get<size_t>();
                    }
                    else if (name.is_string()) {
                        begin = label.find(name.get<std::string>());
                        end = begin == std::string::npos
                                  ? begin
                                  : begin + name.get<std::string>().size();
                    }
                }
                auto line = FString{};
                if (begin < end && end <= label.size()) {
                    line += FString{label.substr(0, begin)};
                    line += FString{label.substr(begin, end - begin),
                                    Palette::statement};
                    line += FString{label.substr(end)};
                }
                else {
                    line = FString{label};
                }
                if (signatures.size() > 1) {
                    line +=
                        FString{"  (+" + std::to_string(signatures.size() - 1) +
                                    " more)",
                                Palette::comment};
                }
                lines.push_back(std::move(line));
                if (signature.contains("documentation")) {
                    for (auto &doc : markdownLines(
                             markupText(signature["documentation"]), 76)) {
                        lines.push_back(std::move(doc));
                    }
                }
            }
            env->context().guiQueue().addTask([env, ticket, lines] {
                auto &window = env->mainWindow();
                if (window.infoTicket() != ticket) {
                    return;
                }
                if (lines.empty()) {
                    if (window.infoKind() == MainWindow::InfoKind::Signature) {
                        window.hideInfo(); // Out of the call
                    }
                    return;
                }
                window.showInfo(MainWindow::InfoKind::Signature, lines);
            });
        },
        [](const nlohmann::json) {});
}

void LspPlugin::formatDocument(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();
    auto *i = instance(editor.path());
    if (!i) {
        env->statusMessage(FString{"no language server for this file"});
        return;
    }
    if (editor.file() && editor.file()->isReadOnly()) {
        return;
    }
    updateBuffer(editor.buffer());
    auto buffer = editor.buffer().shared_from_this();
    const auto revision = buffer->history().revision();
    auto params = nlohmann::json{
        {"textDocument", {{"uri", pathToUri(editor.path())}}},
        {"options", {{"tabSize", 4}, {"insertSpaces", true}}},
    };
    i->client->request(
        "textDocument/formatting",
        params,
        [env, buffer, revision](const nlohmann::json &message) {
            auto edits = message.value("result", nlohmann::json{});
            env->context().guiQueue().addTask([env, buffer, revision, edits] {
                if (buffer->history().revision() != revision) {
                    env->statusMessage(
                        FString{"not formatted: the text changed meanwhile",
                                Palette::error});
                    return;
                }
                if (!edits.is_array() || edits.empty()) {
                    env->statusMessage(FString{"nothing to format"});
                    return;
                }
                buffer->replaceText(applyEdits(buffer->text(), edits));
                env->core().files().updateHighlighting();
                env->statusMessage(FString{"formatted"});
            });
        },
        [env](const nlohmann::json error) {
            const auto text = error.is_object() ? stringMember(error, "message")
                                                : std::string{};
            env->context().guiQueue().addTask([env, text] {
                env->statusMessage(
                    FString{"formatting failed: " + text, Palette::error});
            });
        });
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

void LspPlugin::handleSemanticsTokens(
    std::shared_ptr<Buffer> buffer,
    const std::vector<long> &data,
    const std::vector<std::string> &tokenTypes) {
    auto duration = ProfileDuration{};

    // Over the static highlighting of the same text: types and functions
    // as the server sees them (5 numbers a token: line and start relative to
    // the previous token, length, type in the legend, modifiers)
    staticHighlighting(*_core, *buffer);
    auto line = size_t{0};
    auto start = size_t{0};
    const auto lines = buffer->lines().size();
    for (size_t i = 0; i + 4 < data.size(); i += 5) {
        const auto deltaLine = static_cast<size_t>(data[i]);
        const auto deltaStart = static_cast<size_t>(data[i + 1]);
        const auto length = static_cast<size_t>(data[i + 2]);
        const auto type = static_cast<size_t>(data[i + 3]);
        line += deltaLine;
        start = deltaLine ? deltaStart : start + deltaStart;
        if (line >= lines || type >= tokenTypes.size()) {
            continue;
        }
        const auto format = semanticFormat(tokenTypes[type]);
        if (format == Palette::standard) {
            continue;
        }
        ::format(CursorRange{*buffer, {start, line}, {start + length, line}},
                 format);
    }
    _semanticColoured.insert(buffer->path().string());
    buffer->emitChangeSignal();
}

void LspPlugin::requestSemanticsToken(std::shared_ptr<Buffer> buffer,
                                      Instance &instance) {
    auto duration = ProfileDuration{};
    if (instance.tokenTypes.empty()) {
        return; // Not (yet) known to have them
    }
    auto params = SemanticTokensParams{};
    params.textDocument.uri = pathToUri(buffer->path());

    // The text the server has (the last didOpen or didChange): the answer is
    // for it, and used only if the buffer still has it
    const auto known = _bufferVersions.find(buffer->path().string());
    const auto revision = known != _bufferVersions.end()
                              ? known->second
                              : buffer->history().revision();
    instance.client->request(
        params,
        [this, buffer, revision, types = instance.tokenTypes](
            SemanticTokens data) {
            _core->context().guiQueue().addTask(
                [buffer, data, this, revision, types] {
                    // For the text it was asked for only: a later one has
                    // its own answer coming
                    if (buffer->history().revision() == revision) {
                        handleSemanticsTokens(buffer, data.data, types);
                    }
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

    // Opened before its server was there (a page's server added after the
    // editor): the server hears of it now
    if (!_bufferVersions.contains(buffer.path().string())) {
        i->client->notify(DidOpenTextDocumentParams{
            .textDocument =
                TextDocumentItem{
                    .uri = pathToUri(buffer.path()),
                    .languageId = i->config.languageId,
                    .version = buffer.history().revision(),
                    .text = buffer.text(),
                },
        });
        _bufferVersions[buffer.path().string()] = buffer.history().revision();
        requestSemanticsToken(buffer.shared_from_this(), *i);
        return true;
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

    // The semantic tokens once the typing pauses: a request each key would
    // keep the server busy before the completion asked for after it
    using namespace std::chrono_literals;
    auto &timer = _core->context().timer();
    auto &pending = _semanticTimers[buffer.path().string()];
    timer.cancel(pending);
    pending = timer.setTimeout(
        200ms,
        [this,
         core = _core,
         alive = std::weak_ptr{_alive},
         buffer = buffer.shared_from_this()] {
            // The plugin (this) may be gone; the core is not
            core->context().guiQueue().addTask([this, alive, buffer] {
                if (alive.expired()) {
                    return;
                }
                if (auto *i = instance(buffer->path())) {
                    requestSemanticsToken(buffer, *i);
                }
            });
        });

    return true;
}

void LspComplete::list(std::shared_ptr<IEnvironment> scope,
                       CompleteCallbackT callback) {
    auto client = _lsp->client(scope->editor().buffer().path());

    if (!client) {
        callback({});
        return;
    }

    auto &editor = scope->editor();
    const auto cursor = editor.cursor();
    auto params = nlohmann::json{
        {"textDocument", {{"uri", pathToUri(editor.path())}}},
        {"position", {{"line", cursor.y()}, {"character", cursor.x()}}},
        {"context", {{"triggerKind", 1}}},
    };

    _lsp->updateBuffer(scope->editor().buffer());

    client->request(
        CompletionParams::method,
        params,
        [callback](const nlohmann::json &message) {
            auto result = message.value("result", nlohmann::json{});
            auto items = result.is_array() ? result
                         : result.is_object()
                             ? result.value("items", nlohmann::json::array())
                             : nlohmann::json::array();
            if (!items.is_array()) {
                items = nlohmann::json::array();
            }
            // In the server's order (sortText), as it ranks them
            auto sorted = std::vector<const nlohmann::json *>{};
            for (auto &item : items) {
                if (item.is_object()) {
                    sorted.push_back(&item);
                }
            }
            auto key = [](const nlohmann::json &item) {
                auto sort = stringMember(item, "sortText");
                return sort.empty() ? stringMember(item, "label") : sort;
            };
            std::stable_sort(
                sorted.begin(), sorted.end(), [&key](auto *a, auto *b) {
                    return key(*a) < key(*b);
                });

            auto ret = CompletionList{};
            for (auto *item : sorted) {
                const auto label = stringMember(*item, "label");
                auto filter = stringMember(*item, "filterText");
                if (filter.empty()) {
                    filter = label;
                }
                auto text = std::string{};
                auto range = TextEdit::Range{};
                if (auto edit = item->find("textEdit");
                    edit != item->end() && edit->is_object()) {
                    text = stringMember(*edit, "newText");
                    auto r = edit->value("range", nlohmann::json::object());
                    if (r.is_object() && r.contains("start") &&
                        r.contains("end")) {
                        range.begin =
                            ::Position(r["start"].value("character", 0),
                                       r["start"].value("line", 0));
                        range.end = ::Position(r["end"].value("character", 0),
                                               r["end"].value("line", 0));
                    }
                }
                else {
                    text = stringMember(*item, "insertText");
                }
                if (text.empty()) {
                    text = label;
                }
                if (item->value("insertTextFormat", 1) == 2) {
                    text = withoutSnippetFields(text);
                }
                ret.push_back(ICompletionSource::CompletionItem{
                    .name = label,
                    .description = FString{stringMember(*item, "detail")},
                    .filterText = filter,
                    .lowerCaseText = toLower(filter),
                    .edit =
                        {
                            .range = range,
                            .text = text,
                        },
                });
            }
            callback(std::move(ret));
        },
        [callback](const nlohmann::json) { callback({}); });
}

bool LspComplete::shouldComplete(std::shared_ptr<IEnvironment> env) {
    return static_cast<bool>(_lsp->instance(env->editor().path()));
}

std::string LspComplete::triggerCharacters(std::shared_ptr<IEnvironment> env) {
    auto *instance = _lsp->instance(env->editor().path());
    return instance ? instance->triggerCharacters("completionProvider")
                    : std::string{};
}

bool LspHighlight::highlight(Buffer &buffer) {
    // The server gets the text (and is asked for its semantic tokens, which
    // come later). Until a file has had its first tokens, the static
    // highlighting (the plugins after this one) colours it; after that its
    // colours stay as they are while it is edited, rather than going back
    // to the static ones at every key until the next tokens come.
    return _lsp->updateBuffer(buffer) && _lsp->hasSemanticColours(buffer);
}

bool LspNavigation::gotoSymbol(std::shared_ptr<IEnvironment> env) {

    auto i = _lsp->instance(env->editor().path());
    if (!i) {
        return false;
    }

    _lsp->updateBuffer(env->editor().buffer());
    auto params = TypeDefinitionParams{};
    params.textDocument.uri = pathToUri(env->editor().buffer().path());
    params.position = meditCursorToPosition(env->editor().cursor());
    i->client->request(
        TypeDefinitionParams::method,
        nlohmann::json(params),
        [env](const nlohmann::json &message) {
            // A Location, a list of them or of LocationLinks, or null
            auto result = message.value("result", nlohmann::json{});
            const auto &first =
                result.is_array() && !result.empty() ? result.front() : result;
            if (!first.is_object()) {
                env->context().guiQueue().addTask([env] {
                    env->statusMessage(FString{"no definition found here"});
                });
                return;
            }
            const auto uri = first.contains("targetUri")
                                 ? stringMember(first, "targetUri")
                                 : stringMember(first, "uri");
            const auto range = first.value(
                first.contains("targetSelectionRange") ? "targetSelectionRange"
                                                       : "range",
                nlohmann::json::object());
            const auto start = range.value("start", nlohmann::json::object());
            const auto x = start.value("character", 0);
            const auto y = start.value("line", 0);
            env->context().guiQueue().addTask([env, uri, x, y] {
                env->standardCommands().open(
                    env->shared_from_this(), uriToPath(uri).string(), x, y);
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
