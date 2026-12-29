// medit on any page (docs/embed-design.md): the editors a page makes with
// medit.create (web/embed/medit-embed.js), each a window of its own on its
// own canvas, sharing one core, as the users of a shared session do.

#include "core/context.h"
#include "core/coreenvironment.h"
#include "core/jsjobqueue.h"
#include "core/jstimer.h"
#include "embed/pagediagnostics.h"
#include "lsp/lspclient.h"
#include "plugin/lsp/lspconfiguration.h"
#include "registerdefaultplugins.h"
#include "screen/bufferedscreen.h"
#include "screen/canvasscreen.h"
#include "screen/iframescreen.h"
#include "script/standardcommands.h"
#include "text/buffer.h"
#include "text/history.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <chrono>
#include <emscripten.h>
#include <emscripten/bind.h>
#include <emscripten/val.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>

namespace {

using emscripten::val;
namespace filesystem = std::filesystem;

/// Where the editors' documents are, in memory
const auto root = filesystem::path{"/embed"};

struct PageEditor {
    int id = 0;
    std::shared_ptr<IScreen> canvas;
    std::shared_ptr<IScreen> screen; ///< A BufferedScreen over the canvas
    std::shared_ptr<MainWindow> window;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    val onChange = val::null();
    val onSave = val::null();
    val onOpen = val::null();
    val onEscape = val::null();
    size_t changeTimer = 0;
    std::shared_ptr<Buffer> buffer; ///< Its document, listened to

    Buffer &document() {
        return window->currentEditor()->buffer();
    }
};

/// A language server the page runs (docs/embed-design.md "Language
/// servers"): medit's client sends to `send`, the page gives its answers to
/// receiveFromServer
struct PageServer {
    val send = val::null();
    /// Its client: made when a file of it opens, null again when the
    /// language server plugin drops it (ForgetClient)
    std::shared_ptr<lsp::LspClient *> client =
        std::make_shared<lsp::LspClient *>(nullptr);
};

/// Kept by a page server's client (in its send function): clears the
/// server's pointer to it when the client goes
struct ForgetClient {
    explicit ForgetClient(std::shared_ptr<lsp::LspClient *> slot)
        : slot{std::move(slot)} {}
    ForgetClient(const ForgetClient &) = delete;
    ForgetClient &operator=(const ForgetClient &) = delete;
    ~ForgetClient() {
        *slot = nullptr;
    }
    std::shared_ptr<lsp::LspClient *> slot;
};

struct Embed {
    JsJobQueue jobs;
    JsJobQueue gui;
    JsTimer timer;
    ThreadContext context{jobs, gui, timer};
    std::unique_ptr<CoreEnvironment> core;
    std::map<int, std::unique_ptr<PageEditor>> editors;
    int lastId = 0;
    std::map<int, PageServer> servers;

    Embed() {
        filesystem::create_directories(root);
        // Saving goes to the page (onSave), never by itself
        std::ofstream{root / ".medit.json"} << R"({"autosave": "off"})";
        core = std::make_unique<CoreEnvironment>(context, root);
        registerDefaultPlugins(*core);
        core->plugins().sort();
        timer.start();
        jobs.start();
    }

    PageEditor *find(int id) {
        auto found = editors.find(id);
        return found == editors.end() ? nullptr : found->second.get();
    }
};

std::unique_ptr<Embed> embed;

template <typename T>
T option(const val &options, const char *name, T otherwise) {
    auto value = options[name];
    return value.isUndefined() || value.isNull() ? otherwise : value.as<T>();
}

void handleEvents(int id, const IScreen::EventListT &events) {
    auto *editor = embed->find(id);
    if (!editor) {
        return;
    }
    {
        // What this editor's user types is theirs (undo per user)
        auto author = History::AuthorScope{static_cast<size_t>(id)};
        for (auto &event : events) {
            if (std::holds_alternative<NullEvent>(event)) {
                continue;
            }
            editor->window->handleEvent(event);
        }
    }
    editor->window->triggerRedraw();
    embed->core->presenceChanged(static_cast<size_t>(id));
}

/// The text to the page's onChange, at most every 300 ms
void changed(int id) {
    auto *editor = embed->find(id);
    if (!editor || editor->onChange.isNull()) {
        return;
    }
    embed->timer.cancel(editor->changeTimer);
    editor->changeTimer =
        embed->timer.setTimeout(std::chrono::milliseconds{300}, [id] {
            embed->gui.addTask([id] {
                if (auto *editor = embed->find(id);
                    editor && !editor->onChange.isNull()) {
                    editor->changeTimer = 0;
                    editor->onChange(editor->document().text());
                }
            });
        });
}

/// The page's onEscape, with why ("escape" or "quit") and the keymap
void leave(int id, const char *reason) {
    auto *editor = embed->find(id);
    if (!editor || editor->onEscape.isNull()) {
        return;
    }
    auto event = val::object();
    event.set("reason", std::string{reason});
    event.set("keymap",
              std::string{editor->window->isHuman() ? "human" : "vim"});
    editor->onEscape(event);
}

int create(val canvas, val options) {
    const auto id = ++embed->lastId;
    auto editor = std::make_unique<PageEditor>();
    editor->id = id;

    // Its document: its own, or one shared by the editors that share it;
    // an absolute path is kept (in medit's memory), so a language server
    // the page runs gets the page's names for its files
    const auto name = option<std::string>(options, "path", "untitled.txt");
    const auto share = option<bool>(options, "share", false);
    const auto directory =
        share ? root / "shared" : root / ("editor-" + std::to_string(id));
    const auto path = filesystem::path{name}.is_absolute()
                          ? filesystem::path{name}
                          : directory / filesystem::path{name}.filename();
    filesystem::create_directories(path.parent_path());
    if (!share || !filesystem::exists(path)) {
        std::ofstream{path} << option<std::string>(options, "text", "");
    }

    editor->canvas = createCanvasScreen(canvas);
    editor->screen = std::make_shared<BufferedScreen>(editor->canvas.get());
    editor->window = std::make_shared<MainWindow>(
        *embed->core, *editor->screen, embed->context);
    editor->window->userId(static_cast<size_t>(id));
    editor->screen->subscribe(
        [id, alive = std::weak_ptr{editor->alive}](IScreen::EventListT events) {
            embed->gui.addTask([id, alive, events = std::move(events)] {
                if (!alive.expired()) {
                    handleEvents(id, events);
                }
            });
        });

    editor->window->open(path);
    editor->window->keymapOverride(
        option<std::string>(options, "keymap", "human"));
    editor->window->options({
        .sidebar = option<bool>(options, "sidebar", false),
        .console = option<bool>(options, "console", false),
        .statusLine = option<bool>(options, "statusLine", true),
        .lineNumbers = option<bool>(options, "lineNumbers", true),
        .palette = option<bool>(options, "palette", true),
        .ownDocument = option<bool>(options, "ownDocument", true),
        .lockKeymap = option<bool>(options, "lockKeymap", false),
        .readOnly = option<bool>(options, "readOnly", false),
    });
    editor->window->onOpenElsewhere(
        [id](const filesystem::path &path, int x, int y) {
            auto *editor = embed->find(id);
            if (!editor || editor->onOpen.isNull()) {
                return false;
            }
            auto place = val::object();
            place.set("path", path.string());
            place.set("line", y + 1);
            place.set("column", x + 1);
            editor->onOpen(place);
            return true;
        });
    // Leaving the editor: Escape with nothing to cancel (human keys), or
    // quit (from the palette, or Ctrl+W with nothing else to close), which
    // would otherwise stop medit on the page
    editor->window->onEscape([id] { leave(id, "escape"); });
    editor->window->onQuit([id] { leave(id, "quit"); });
    editor->window->onSave([id](Buffer &buffer) {
        if (auto *editor = embed->find(id);
            editor && !editor->onSave.isNull()) {
            editor->onSave(buffer.text());
        }
    });
    editor->buffer = editor->document().shared_from_this();
    editor->buffer->subscribe([id] { changed(id); }, editor.get());

    embed->editors.emplace(id, std::move(editor));
    return id;
}

std::string text(int id) {
    auto *editor = embed->find(id);
    return editor ? editor->document().text() : std::string{};
}

void setText(int id, std::string text) {
    if (auto *editor = embed->find(id)) {
        auto &buffer = editor->document();
        auto writable = Buffer::Writable{buffer}; // Also when read-only
        buffer.text(text);
        embed->core->files().updateHighlighting();
        editor->window->triggerRedraw();
    }
}

/// The page's diagnostics, shown like a language server's (replacing those
/// the page gave before); an empty list clears them
void setDiagnostics(int id, val list) {
    auto *editor = embed->find(id);
    if (!editor) {
        return;
    }
    auto page = std::vector<PageDiagnostic>{};
    const auto length =
        list["length"].isUndefined() ? 0u : list["length"].as<unsigned>();
    for (unsigned i = 0; i < length; ++i) {
        const auto item = list[i];
        page.push_back({
            .line = option<long>(item, "line", 1),
            .column = option<long>(item, "column", 1),
            .endLine = option<long>(item, "endLine", 0),
            .endColumn = option<long>(item, "endColumn", 0),
            .severity = option<std::string>(item, "severity", "error"),
            .message = option<std::string>(item, "message", ""),
        });
    }
    // Not through the buffer's change signal: that is the page's onChange
    editor->document().diagnostics().publish(pageDiagnosticsSource,
                                             toDiagnostics(page));
    editor->window->triggerRedraw();
}

/// Moves the cursor to a line and column (from 1) and scrolls it into view
void gotoPosition(int id, long line, long column) {
    auto *editor = embed->find(id);
    if (!editor) {
        return;
    }
    auto *view = editor->window->currentEditor();
    auto &buffer = view->buffer();
    const auto y = static_cast<size_t>(line > 1 ? line - 1 : 0);
    const auto x = static_cast<size_t>(column > 1 ? column - 1 : 0);
    view->cursor(Cursor{buffer, x, y}, true); // Fitted into the buffer
    view->fitCursor();
    editor->window->triggerRedraw();
}

/// "human" or "vim": the keymap now (the user may have switched it)
std::string keymapName(int id) {
    if (auto *editor = embed->find(id)) {
        return editor->window->isHuman() ? "human" : "vim";
    }
    return {};
}

/// "human" or "vim", as the option at creation
void setKeymap(int id, std::string keymap) {
    if (auto *editor = embed->find(id)) {
        editor->window->keymapOverride(keymap);
        editor->window->triggerRedraw();
    }
}

/// A language server for files with options.extensions ([".msp"]), before
/// the first of them opens: options.send(text) gets each message from medit
int addLanguageServer(val options) {
    const auto id = static_cast<int>(embed->servers.size()) + 1;
    embed->servers[id].send = options["send"];
    auto extensions = std::vector<filesystem::path>{};
    for (auto &extension :
         emscripten::vecFromJSArray<std::string>(options["extensions"])) {
        extensions.emplace_back(extension);
    }
    LspConfiguration::addServer(
        std::move(extensions),
        option<std::string>(options, "name", "language server"),
        option<std::string>(options, "languageId", "plaintext"),
        [id] {
            auto slot = embed->servers[id].client;
            auto forget = std::make_shared<ForgetClient>(slot);
            auto client = std::make_unique<lsp::LspClient>(
                [id, forget](std::string message) {
                    auto &server = embed->servers[id];
                    if (!server.send.isNull()) {
                        server.send(message);
                    }
                });
            *slot = client.get();
            return client;
        });
    // Editors made before it: their files go to it at the next highlighting
    for (auto &buffer : embed->core->files().buffers()) {
        buffer->isColorsOld(true);
    }
    embed->core->files().updateHighlighting();
    return id;
}

/// A message from the page's server (its JSON text)
void receiveFromServer(int id, std::string message) {
    auto found = embed->servers.find(id);
    if (found == embed->servers.end() || !*found->second.client) {
        return;
    }
    try {
        (*found->second.client)->receive(message);
    }
    catch (std::exception &e) {
        val::global("console").call<void>(
            "error",
            std::string{"medit: the language server's message failed: "} +
                e.what());
    }
}

/// Where the cursor is: {line, column}, from 1 as for goto
val cursorPosition(int id) {
    auto ret = val::object();
    if (auto *editor = embed->find(id)) {
        const auto cursor = editor->window->currentEditor()->cursor();
        ret.set("line", static_cast<int>(cursor.y()) + 1);
        ret.set("column", static_cast<int>(cursor.x()) + 1);
    }
    return ret;
}

/// Runs a command by name, as the palette does ("format_document", "hover")
bool runCommand(int id, std::string name) {
    auto *editor = embed->find(id);
    if (!editor) {
        return false;
    }
    auto &commands = StandardCommands::get().namedCommands;
    auto found = commands.find(name);
    if (found == commands.end() || !found->second.f) {
        return false;
    }
    {
        auto author = History::AuthorScope{static_cast<size_t>(id)};
        found->second.f(editor->window->env().shared_from_this());
    }
    embed->core->files().updateHighlighting();
    editor->window->triggerRedraw();
    return true;
}

/// The text of the editor's rows as drawn (for the page's tests)
val screenRows(int id) {
    auto ret = val::array();
    if (auto *editor = embed->find(id)) {
        if (auto *frames = dynamic_cast<IFrameScreen *>(editor->canvas.get())) {
            for (auto &row : frames->rows()) {
                ret.call<void>("push", row);
            }
        }
    }
    return ret;
}

void onOpen(int id, val callback) {
    if (auto *editor = embed->find(id)) {
        editor->onOpen = callback;
    }
}

void onEscape(int id, val callback) {
    if (auto *editor = embed->find(id)) {
        editor->onEscape = callback;
    }
}

void onChange(int id, val callback) {
    if (auto *editor = embed->find(id)) {
        editor->onChange = callback;
    }
}

void onSave(int id, val callback) {
    if (auto *editor = embed->find(id)) {
        editor->onSave = callback;
    }
}

void destroy(int id) {
    auto found = embed->editors.find(id);
    if (found == embed->editors.end()) {
        return;
    }
    auto &editor = *found->second;
    embed->timer.cancel(editor.changeTimer);
    editor.buffer->unsubscribe(&editor);
    auto buffer = editor.buffer;
    embed->editors.erase(found); // Its window, screen and text field go
    // Its document too, unless another editor shows it: an editor made
    // later for the same path starts from its own text (and a language
    // server hears that the file closed)
    for (auto &[other, page] : embed->editors) {
        if (&page->document() == buffer.get()) {
            return;
        }
    }
    embed->core->files().close(buffer);
}

} // namespace

EMSCRIPTEN_BINDINGS(medit_embed) {
    emscripten::function("create", &create);
    emscripten::function("text", &text);
    emscripten::function("setText", &setText);
    emscripten::function("onChange", &onChange);
    emscripten::function("onSave", &onSave);
    emscripten::function("setDiagnostics", &setDiagnostics);
    emscripten::function("gotoPosition", &gotoPosition);
    emscripten::function("setKeymap", &setKeymap);
    emscripten::function("keymapName", &keymapName);
    emscripten::function("destroy", &destroy);
    emscripten::function("addLanguageServer", &addLanguageServer);
    emscripten::function("cursorPosition", &cursorPosition);
    emscripten::function("runCommand", &runCommand);
    emscripten::function("screenRows", &screenRows);
    emscripten::function("onOpen", &onOpen);
    emscripten::function("onEscape", &onEscape);
    emscripten::function("receiveFromServer", &receiveFromServer);
}

int main() {
    embed = std::make_unique<Embed>();
    // Each frame: what is queued, then each editor drawn and its input read
    emscripten_set_main_loop(
        [] {
            embed->gui.work(false);
            for (auto &[id, editor] : embed->editors) {
                editor->window->refreshScreen();
                if (auto *frames =
                        dynamic_cast<IFrameScreen *>(editor->canvas.get())) {
                    frames->step();
                }
            }
        },
        0,
        false);
    return 0;
}
