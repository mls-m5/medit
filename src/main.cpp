#include "main.h"
#include "core/context.h"
#include "core/coreenvironment.h"
#include "core/icommandrunner.h"
#include "core/isharing.h"
#include "core/jobqueue.h"
#include "core/meditlog.h"
#include "core/os.h"
#include "core/profiler.h"
#include "core/threadname.h"
#include "core/timer.h"
#include "core/version.h"
#include "files/config.h"
#include "files/project.h"
#include "registerdefaultplugins.h"
#include "screen/bufferedscreen.h"
#include "screen/iconnection.h"
#include "settings.h"
#include "text/history.h"
#include "thinmain.h"
#include "views/mainwindow.h"
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <unistd.h>
#include <vector>

#include "screen/guiscreen.h"
#include "screen/iframescreen.h"

#ifdef __EMSCRIPTEN__

#include "core/jsjobqueue.h"
#include "core/jstimer.h"
#include "screen/canvasscreen.h"
#include <emscripten.h>
#include <emscripten/val.h>

// One thread: the browser's. The queues and the timer run on its event loop.
using QueueType = JsJobQueue;
using TimerType = JsTimer;

#else

#include "core/fifofile.h"
#include "remote/fifoconnection.h"
#include "remote/tcpserver.h"
#include "remote/webserver.h"
#include "screen/deserializescreen.h"
#include "screen/hello.h"
#include "screen/ncursesscreen.h"
#include "screen/serializescreen.h"

// using ScreenType = GuiScreen;
using QueueType = JobQueue;
using TimerType = Timer;

#endif

std::unique_ptr<IGuiScreen> createScreen() {
    return createGuiScreen();
}

namespace {

/// Called when a user leaves: their id, and whether they quit (rather than
/// their connection dropping).
using LeaveT = std::function<void(size_t id, bool quit)>;

struct User {
    std::shared_ptr<IScreen> nativeScreen;
    std::shared_ptr<IScreen> screen;
    std::shared_ptr<MainWindow> mainWindow;
    size_t id = 0;
    /// Tasks queued for this user do nothing once it is gone
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::shared_ptr<IConnection> connection;

    User(const Settings &settings,
         CoreEnvironment &core,
         ThreadContext &context,
         size_t id,
         LeaveT leave)
        : id{id} {
#ifdef __EMSCRIPTEN__
        // In a browser: the SDL screen on the page's canvas, or the canvas'
        // own text drawing (--canvas).
        if (settings.style == UiStyle::Canvas) {
            nativeScreen = createCanvasScreen();
        }
        else {
            nativeScreen = createScreen();
        }
#else
        if (settings.style == UiStyle::Terminal) {
            nativeScreen = std::make_unique<NCursesScreen>();
        }
        else if (settings.style == UiStyle::Remote) {
            auto deserializeScreen =
                std::make_shared<DeserializeScreen>(createScreen());

            nativeScreen = std::make_unique<SerializeScreen>(deserializeScreen);
        }
        else if (settings.style == UiStyle::FifoServer) {
            std::cout << "starting fifo server..." << std::endl;
            auto fifo = std::make_shared<FifoConnection>(
                createFifo(fifoClientOutPath()),
                createFifo(fifoClientInPath()));
            nativeScreen = std::make_unique<SerializeScreen>(fifo);
        }
        else if (settings.style == UiStyle::TcpServer ||
                 settings.style == UiStyle::WebServer) {
            /// Since a tcp server can host multiple clients it needs to be
            /// handled differently
            throw std::runtime_error{"server should be handled differently"};
        }
        else {
            nativeScreen = createScreen();
        }
#endif
        setup(settings, core, context, std::move(leave));
    }

#ifndef __EMSCRIPTEN__
    /// `serialized`: the SerializeScreen on `conn`, which may have been
    /// drawn on already (waiting to be let in)
    User(std::shared_ptr<IConnection> conn,
         std::unique_ptr<IScreen> serialized,
         CoreEnvironment &core,
         const Settings &settings,
         ThreadContext &context,
         size_t id,
         LeaveT leave)
        : id{id}
        , connection{conn} {
        nativeScreen = std::move(serialized);
        conn->onClose([leave, id] { leave(id, false); });
        // Everyone connecting lands in the lounge, not the start screen; a
        // file the server was started with is opened behind it.
        auto own = settings;
        own.showWelcome = false;
        setup(own, core, context, leave);
        mainWindow->showLounge();
        // One of several: what each switches is their own
        mainWindow->sharedSession(true);
        mainWindow->sharedSessionGuest(true);
    }
#endif

    ~User() {
        // No more events for this user, and no notice when its connection
        // closes now.
        if (nativeScreen) {
            nativeScreen->unsubscribe();
        }
        if (connection) {
            connection->onClose({});
        }
    }

    void setup(const Settings &settings,
               CoreEnvironment &core,
               ThreadContext &context,
               LeaveT leave) {
        screen = std::make_unique<BufferedScreen>(nativeScreen.get());
        screen->subscribe([this, weak = std::weak_ptr{alive}, &context](
                              IScreen::EventListT list) {
            context.guiQueue().addTask([e = std::move(list), this, weak] {
                if (weak.expired()) {
                    return;
                }
                {
                    // What this user edits is theirs (undo per user)
                    auto author = History::AuthorScope{id};
                    handleEvents(e);
                }
                // Where this user is may have changed: the others show it.
                if (!weak.expired()) {
                    mainWindow->env().core().presenceChanged(id);
                }
            });
        });

        mainWindow = std::make_shared<MainWindow>(core, *screen, context);
        mainWindow->onQuit([leave, id = id] { leave(id, true); });
        mainWindow->userId(id);
        if (!settings.keymap.empty()) {
            mainWindow->keymapOverride(settings.keymap);
        }

        if (settings.file.empty()) {
            mainWindow->updateLocatorBuffer();
            if (settings.showWelcome) {
                mainWindow->showWelcome();
            }
        }
        else if (std::filesystem::is_directory(settings.file)) {
            // Handled elsewhere
        }
        else {
            mainWindow->open(settings.file);
            mainWindow->currentEditor()->removeEmptyUnsavedBufferHistory();
        }
    }

    void handleEvents(const IScreen::EventListT &list) {
        for (auto &c : list) {
            if (std::holds_alternative<NullEvent>(c)) {
                return;
            }

            if (auto key = std::get_if<KeyEvent>(&c)) {
                if (*key == Key::Quit) {
                    mainWindow->quit();
                    return;
                }

                if (*key != Key::Unknown) {
                    handleKey(c, *mainWindow, *screen);
                }
            }
            else {
                handleKey(c, *mainWindow, *screen);
            }
            mainWindow->triggerRedraw();
        }
    }

    void handleKey(Event e, MainWindow &mainWindow, IScreen &screen) {
        // TODO: Consider moving this function to mainWindow
        if (auto c = std::get_if<KeyEvent>(&e)) {
            mainWindow._env->key(*c);
            mainWindow.keyPress(mainWindow.env().shared_from_this());
            mainWindow.resize();
        }
        if (auto p = std::get_if<PasteEvent>(&e)) {
            mainWindow.paste(p->text);
        }
        if (auto p = std::get_if<ResizeEvent>(&e)) {
            mainWindow.resize(p->width, p->height);
        }
        if (auto ce = std::get_if<MouseDownEvent>(&e)) {
            mainWindow.mouseDown(ce->x, ce->y);
        }
        if (auto ce = std::get_if<MouseMoveEvent>(&e)) {
            mainWindow.mouseMove(ce->x, ce->y);
        }
        if (auto ce = std::get_if<MouseUpEvent>(&e)) {
            mainWindow.mouseUp(ce->x, ce->y);
        }
        if (auto ce = std::get_if<MouseWheelEvent>(&e)) {
            mainWindow.mouseWheel(ce->x, ce->y, ce->steps);
        }
    }
};

struct MainData
#ifndef __EMSCRIPTEN__
    : public ISharing
#endif
{
    std::unique_ptr<CoreEnvironment> core;
    std::shared_ptr<IJobQueue> guiQueue;
    std::shared_ptr<IJobQueue> jobQueue;
    std::shared_ptr<ITimer> timer;
    std::shared_ptr<ITimer> guiLoopTimer;
    std::shared_ptr<ThreadContext> context;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<TcpServer> server;
    std::unique_ptr<WebServer> webServer;

    /// share: someone connected, not let in yet
    struct Waiting {
        size_t id = 0;
        std::shared_ptr<IConnection> connection;
        std::unique_ptr<SerializeScreen> screen;
        std::string name; ///< What they said, when they asked
    };
    /// share (see ISharing); before the users, so they go first
    struct Shared {
        std::unique_ptr<WebServer> server;
        std::unique_ptr<RunningCommand> ssh;
        size_t host = 0;
        std::string approval;
        std::string address;
        std::vector<size_t> guests;
        std::vector<Waiting> waiting;
    };
    std::optional<Shared> shared;
    /// Counts the sharings, so that a stale ssh exit is ignored
    size_t shareGeneration = 0;
    std::optional<Settings> startSettings;

    std::string share(size_t host) override;
    std::string stopSharing() override;
    bool isSharing() const override {
        return shared.has_value();
    }
    void sharedConnection(std::shared_ptr<IConnection> connection);
    void letIn(size_t id, bool yes);
    /// Asks the host (or anyone, see share_approval) about a guest who said
    /// who they are
    void askToLetIn(size_t id,
                    const std::string &name,
                    const std::string &message);
    User *user(size_t id) {
        for (auto &user : users) {
            if (user->id == id) {
                return user.get();
            }
        }
        return nullptr;
    }
#endif
    std::vector<std::unique_ptr<User>> users;
    /// Without --host: the user at medit's own screen
    size_t localUser = 0;
    size_t lastUserId = 0;
    bool isServer = false;
    bool keepRunning = false;
    std::chrono::seconds linger{};

    MainData() = default; // Static initialization

    /// Removes the user, later on the GUI thread (it may be handling that
    /// user's events now). medit stops when the last user has left: at once
    /// when they quit, after `linger` when a server's last connection
    /// dropped, never with --keep-running.
    void leave(size_t id, bool quit);

    void start(const Settings &settings);

    void loop();

    void stop();

    void quit();
};

// Its defined publicly so that emscripten can keep it after the main function
// exits
std::unique_ptr<MainData> mainData;

#ifdef __EMSCRIPTEN__
/// The version in the page's caption (web/shell.html)
void showVersionOnPage() {
    auto element =
        emscripten::val::global("document")
            .call<emscripten::val>("getElementById", std::string{"version"});
    if (!element.isNull()) {
        element.set("textContent",
                    std::string{"\u00b7 "} + meditVersion().text());
    }
}
#endif

void MainData::start(const Settings &settings) {
#ifdef __EMSCRIPTEN__
    showVersionOnPage();
#endif
    jobQueue = std::make_shared<QueueType>();
    guiQueue = std::make_shared<QueueType>();
    timer = std::make_shared<TimerType>();

    context = std::make_shared<ThreadContext>(*jobQueue, *guiQueue, *timer);

    mainData->core = std::make_unique<CoreEnvironment>(*context, settings.file);

#ifndef __EMSCRIPTEN__
    core->sharing(this);
    startSettings = settings;
#endif
    registerDefaultPlugins(*core);
    core->plugins().sort();

    timer->start();
    jobQueue->start();

#ifndef __EMSCRIPTEN__
    if (settings.style == UiStyle::TcpServer ||
        settings.style == UiStyle::WebServer) {
        isServer = true;
        // The server's messages, and medit's errors, in its terminal
        addLogSink({.channels = {std::string{Channel::server}}},
                   terminalSink());
        addLogSink({.channels = {std::string{Channel::editor}},
                    .lowest = LogLevel::error},
                   terminalSink());
        keepRunning = settings.keepRunning;
        linger = settings.linger;
        auto accept = [this, settings](std::shared_ptr<IConnection> conn) {
            guiQueue->addTask([this, conn, settings] {
                users.push_back(std::make_unique<User>(
                    conn,
                    std::make_unique<SerializeScreen>(conn),
                    *core,
                    settings,
                    *context,
                    ++lastUserId,
                    [this](size_t id, bool quit) { leave(id, quit); }));
                log(Channel::server) << "user " << lastUserId << " connected ("
                                     << users.size() << " in all)";
            });
        };
        if (settings.style == UiStyle::TcpServer) {
            server =
                std::make_unique<TcpServer>(settings.address, settings.port);
            log(Channel::server)
                << "version " << meditVersion().text() << " listening on "
                << settings.address << ":" << settings.port;
            server->accept(accept);
        }
        else {
            auto options = WebServer::Options{
                .address = settings.address,
                .socket = settings.socket,
                .root = settings.webRoot,
                .token =
                    settings.token.empty() ? randomToken() : settings.token,
            };
            // TCP unless only a socket was asked for
            if (settings.portGiven || settings.socket.empty()) {
                options.port = settings.port;
            }
            webServer = std::make_unique<WebServer>(options);
            log(Channel::server) << "version " << meditVersion().text();
            if (options.port) {
                log(Channel::server)
                    << "open http://"
                    << (settings.address.find(':') != std::string::npos
                            ? "[" + settings.address + "]" // IPv6
                            : settings.address)
                    << ":" << webServer->port() << "/?token=" << options.token;
            }
            if (!options.socket.empty()) {
                log(Channel::server)
                    << "listening on " << options.socket.string()
                    << "; the address's token is " << options.token;
            }
            webServer->accept(accept);
        }
    }
    else
#endif
    {
        users.push_back(std::make_unique<User>(
            settings,
            *core,
            *context,
            ++lastUserId,
            [this](size_t id, bool quit) { leave(id, quit); }));
        localUser = lastUserId;
    }
}

void MainData::leave(size_t id, bool quit) {
    guiQueue->addTask([this, id, quit] {
        const auto removed = std::erase_if(
            users, [id](const auto &user) { return user->id == id; });
        if (!removed) {
            return; // Already gone: it quit, then its connection closed
        }
        if (isServer) {
            log(Channel::server)
                << "user " << id << (quit ? " quit" : " disconnected") << " ("
                << users.size() << " left)";
        }
#ifndef __EMSCRIPTEN__
        if (shared) {
            std::erase(shared->guests, id);
        }
        // The one at medit's own screen quit: sharing ends with medit (the
        // process must not go on unseen in their terminal).
        if (!isServer && id == localUser) {
            quitMedit(*context);
            return;
        }
#endif
        if (!users.empty() || keepRunning) {
            return;
        }
        if (!isServer || quit) {
            quitMedit(*context);
            return;
        }
        // The last connection dropped: someone may come back.
        timer->setTimeout(linger, [this] {
            guiQueue->addTask([this] {
                if (users.empty()) {
                    log(Channel::server) << "nobody came back; stopping";
                    quitMedit(*context);
                }
            });
        });
    });
}

#ifndef __EMSCRIPTEN__
namespace {

/// Where share serves its socket: $XDG_RUNTIME_DIR/medit (only this user)
std::filesystem::path shareSocketPath() {
    const auto *runtime = std::getenv("XDG_RUNTIME_DIR");
    auto directory =
        std::filesystem::path{runtime && *runtime ? runtime : "/tmp"} / "medit";
    std::filesystem::create_directories(directory);
    std::filesystem::permissions(directory,
                                 std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace);
    return directory / ("share-" + std::to_string(::getpid()) + ".sock");
}

} // namespace

std::string MainData::share(size_t host) {
    const auto &settings = core->project().settings();
    if (settings.webRoot.empty()) {
        return "share: set web_root to the browser client's files "
               "(build/emscripten/client, see docs/build.md)";
    }
    auto options =
        WebServer::Options{.root = settings.webRoot, .token = randomToken()};
    const auto tunnel = !settings.shareSshHost.empty();
    if (tunnel) {
        options.socket = shareSocketPath();
    }
    else {
        options.port =
            settings.sharePort ? static_cast<int>(settings.sharePort) : 4304;
    }

    auto sharing = Shared{};
    try {
        sharing.server = std::make_unique<WebServer>(options);
    }
    catch (const std::exception &e) {
        return std::string{"share: can't serve: "} + e.what();
    }
    sharing.host = host;
    sharing.approval =
        settings.shareApproval.empty() ? "host" : settings.shareApproval;
    sharing.address =
        tunnel ? settings.shareUrl + "?token=" + options.token
               : "http://localhost:" + std::to_string(sharing.server->port()) +
                     "/?token=" + options.token;
    sharing.server->accept([this](std::shared_ptr<IConnection> connection) {
        guiQueue->addTask(
            [this, connection] { sharedConnection(std::move(connection)); });
    });

    const auto generation = ++shareGeneration;
    if (tunnel) {
        auto forward =
            settings.shareRemoteSocket + ":" + options.socket.string();
        // ssh's last complaint, for the host (from ssh's thread)
        auto lastError = std::make_shared<std::pair<std::mutex, std::string>>();
        // No questions (BatchMode): a key or an agent, else it fails.
        sharing.ssh = core->commandRunner().start(
            Command{{"ssh",
                     "-N",
                     "-o",
                     "BatchMode=yes",
                     "-o",
                     "ExitOnForwardFailure=yes",
                     "-o",
                     "ServerAliveInterval=30",
                     "-R",
                     forward,
                     settings.shareSshHost}},
            CommandOutput::lines(
                [](std::string_view line) { log(Channel::server) << line; },
                [lastError](std::string_view line) {
                    log(Channel::server, LogLevel::warning) << "ssh: " << line;
                    auto lock = std::lock_guard{lastError->first};
                    lastError->second = line;
                }),
            [this, generation, lastError](const CommandResult &result) {
                const auto code = result.exitCode;
                auto why = std::string{};
                {
                    auto lock = std::lock_guard{lastError->first};
                    why = lastError->second;
                }
                if (code == -1) {
                    why = "ssh could not be started";
                }
                guiQueue->addTask([this, generation, code, why] {
                    if (!shared || generation != shareGeneration) {
                        return; // Stopped already
                    }
                    const auto host = shared->host;
                    stopSharing();
                    if (auto *u = user(host)) {
                        u->mainWindow->statusMessage(
                            FString{"sharing stopped: ssh ended (" +
                                        std::to_string(code) + ")" +
                                        (why.empty() ? "" : ": " + why),
                                    Palette::error});
                    }
                });
            });
    }

    shared = std::move(sharing);
    // Each window's toggles are its own now (see sharedSession).
    for (auto &u : users) {
        u->mainWindow->sharedSession(true);
    }
    if (auto *u = user(host)) {
        u->mainWindow->copyToClipboard(shared->address);
    }
    log(Channel::server) << "sharing at " << shared->address;
    return "sharing at " + shared->address + " (copied)";
}

std::string MainData::stopSharing() {
    if (!shared) {
        return "not sharing";
    }
    auto ending = std::move(*shared);
    shared.reset();
    ++shareGeneration;
    ending.ssh.reset(); // Stops the tunnel
    for (auto id : ending.guests) {
        std::erase_if(users, [id](const auto &u) { return u->id == id; });
    }
    ending.waiting.clear();
    ending.server.reset();
    for (auto &u : users) {
        if (u->id == localUser) {
            u->mainWindow->sharedSession(false);
        }
    }
    log(Channel::server) << "sharing stopped";
    return "sharing stopped";
}

void MainData::sharedConnection(std::shared_ptr<IConnection> connection) {
    if (!shared) {
        connection->close();
        return;
    }
    const auto id = ++lastUserId;
    auto screen = std::make_unique<SerializeScreen>(connection);
    connection->onClose([this, id] {
        guiQueue->addTask([this, id] {
            if (shared) {
                std::erase_if(shared->waiting,
                              [id](auto &w) { return w.id == id; });
            }
        });
    });
    shared->waiting.push_back({id, connection, std::move(screen)});
    log(Channel::server) << "user " << id << " is waiting to be let in";

    if (shared->approval == "none") {
        letIn(id, true);
        return;
    }
    // Asked when the guest has said who they are
    auto &waitingScreen = *shared->waiting.back().screen;
    waitingScreen.draw(0, 0, FString{"medit: waiting to be let in..."});
    waitingScreen.refresh();
    waitingScreen.onIntroduce([this, id](std::string name,
                                         std::string message) {
        guiQueue->addTask(
            [this, id, name = std::move(name), message = std::move(message)] {
                askToLetIn(id, name, message);
            });
    });
    waitingScreen.askWho();
}

void MainData::askToLetIn(size_t id,
                          const std::string &name,
                          const std::string &message) {
    if (!shared || std::none_of(shared->waiting.begin(),
                                shared->waiting.end(),
                                [id](auto &w) { return w.id == id; })) {
        return;
    }
    // From the guest: shown as plain text, and not too much of it
    auto who = plainText(name, 40);
    for (auto &w : shared->waiting) {
        if (w.id == id) {
            w.name = who;
        }
    }
    if (who.empty()) {
        who = "someone";
    }
    who += " (user " + std::to_string(id) + ")";
    const auto said = plainText(message, 120);
    log(Channel::server) << who << " asks to be let in"
                         << (said.empty() ? "" : ": " + said);

    auto approvers = std::vector<User *>{};
    if (shared->approval == "host" || shared->approval.empty()) {
        if (auto *host = user(shared->host)) {
            approvers.push_back(host);
        }
    }
    if (shared->approval == "anyone" || approvers.empty()) {
        for (auto &u : users) {
            approvers.push_back(u.get());
        }
    }
    if (approvers.empty()) {
        letIn(id, true);
        return;
    }
    for (auto *approver : approvers) {
        approver->mainWindow->askToLetIn(
            who, said, [this, id](bool yes) { letIn(id, yes); });
    }
}

void MainData::letIn(size_t id, bool yes) {
    if (!shared) {
        return;
    }
    auto it = std::find_if(shared->waiting.begin(),
                           shared->waiting.end(),
                           [id](auto &w) { return w.id == id; });
    if (it == shared->waiting.end()) {
        return; // Answered already, or gone
    }
    auto waiting = std::move(*it);
    shared->waiting.erase(it);
    if (!yes) {
        waiting.screen->clear();
        waiting.screen->draw(0, 0, FString{"medit: you were not let in"});
        waiting.screen->refresh();
        waiting.connection->close();
        log(Channel::server) << "user " << id << " was turned away";
        return;
    }
    waiting.connection->onClose({});
    auto guest = std::make_unique<User>(
        waiting.connection,
        std::move(waiting.screen),
        *core,
        *startSettings,
        *context,
        id,
        [this](size_t id, bool quit) { leave(id, quit); });
    if (!waiting.name.empty()) {
        guest->mainWindow->userName(waiting.name);
    }
    users.push_back(std::move(guest));
    shared->guests.push_back(id);
    log(Channel::server) << "user " << id << " was let in (" << users.size()
                         << " in all)";
}
#endif

void MainData::stop() {
#ifndef __EMSCRIPTEN__
    if (shared) {
        stopSharing();
    }
#endif
    if (core) {
        core->sharing(nullptr);
        // Their watchers post to the queues.
        core->files().stopWatching();
        core->project().stopWatching();
    }
    jobQueue->stop();
    timer->stop();
    guiQueue->stop();
}

void MainData::loop() {

#ifdef __EMSCRIPTEN__
    // The browser's main loop, each frame: what is queued, then a redraw
    // and the screen's input and drawing.
    emscripten_set_main_loop(
        [] {
            if (!mainData) {
                return;
            }
            mainData->guiQueue->work(false);
            for (auto &user : mainData->users) {
                user->mainWindow->refreshScreen();
                if (auto *frames = dynamic_cast<IFrameScreen *>(
                        user->nativeScreen.get())) {
                    frames->step();
                }
            }
        },
        0,
        false);
#else
    while (!medit::main::shouldQuit) {
        guiQueue->work(true, [this]() {
            for (auto &user : users) {
                user->mainWindow->refreshScreen();
            }
        });
    }
#endif
}

void MainData::quit() {
    quitMedit(*context);
}
} // namespace

int main(int argc, char **argv) {
    auto settings = Settings{argc, argv};
    medit::main::startArguments.assign(argv + (argc > 0 ? 1 : 0), argv + argc);

    // The main thread's name is the process's name, so it stays "medit" for
    // `pkill medit` and `killall medit`; gdb shows it for thread 1. The
    // profiler calls it "main".
    setThreadName("medit");
    setProfilerThreadName("main");
    setupSignals([]() {
        if (mainData) {
            mainData->quit();
        }
    });

    if (settings.enablePerformanceProfiling) {
        enableProfiling();
    }

#ifndef __EMSCRIPTEN__
    if (settings.style == UiStyle::FifoClient ||
        settings.style == UiStyle::TcpClient) {
        return thinMain(settings);
    }
#endif

    mainData = std::make_unique<MainData>();
    try {
        mainData->start(settings);
    }
    catch (const std::exception &e) {
        const auto message = std::string{e.what()};
#ifndef __EMSCRIPTEN__
        mainData->stop();
#endif
        // After tearing down, since std::cerr goes to the editor's log while
        // the core exists.
        mainData = {};
        std::cerr << "medit: " << message << "\n";
        if (settings.style == UiStyle::Matgui) {
            std::cerr << "medit: use --cli to start in the terminal\n";
        }
        return 1;
    }
    setProfilerThreadName("main loop");

    mainData->loop();
#ifndef __EMSCRIPTEN__
    mainData->stop();
    mainData = {};
#endif

    if (medit::main::shouldRestart) {
        restartWithArguments(medit::main::restartArguments);
    }

    return 0;
}
