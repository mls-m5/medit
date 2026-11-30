#include "main.h"
#include "core/context.h"
#include "core/coreenvironment.h"
#include "core/jobqueue.h"
#include "core/os.h"
#include "core/profiler.h"
#include "core/threadname.h"
#include "core/timer.h"
#include "files/config.h"
#include "files/project.h"
#include "registerdefaultplugins.h"
#include "screen/bufferedscreen.h"
#include "settings.h"
#include "thinmain.h"
#include "views/mainwindow.h"
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "screen/guiscreen.h"
#include "screen/iframescreen.h"

#ifdef __EMSCRIPTEN__

#include "core/jsjobqueue.h"
#include "core/jstimer.h"
#include "screen/canvasscreen.h"
#include <emscripten.h>

// One thread: the browser's. The queues and the timer run on its event loop.
using QueueType = JsJobQueue;
using TimerType = JsTimer;

#else

#include "core/fifofile.h"
#include "remote/fifoconnection.h"
#include "remote/tcpserver.h"
#include "screen/deserializescreen.h"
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

struct User {
    std::shared_ptr<IScreen> nativeScreen;
    std::shared_ptr<IScreen> screen;
    std::shared_ptr<MainWindow> mainWindow;

    User(const Settings &settings,
         CoreEnvironment &core,
         ThreadContext &context) {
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
        else if (settings.style == UiStyle::TcpServer) {
            /// Since a tcp server can host multiple clients it needs to be
            /// handled differently
            throw std::runtime_error{"server should be handled differently"};
        }
        else {
            nativeScreen = createScreen();
        }
#endif
        setup(settings, core, context);
    }

#ifndef __EMSCRIPTEN__
    User(std::shared_ptr<IConnection> conn,
         CoreEnvironment &core,
         const Settings &settings,
         ThreadContext &context) {
        nativeScreen = std::make_unique<SerializeScreen>(conn);
        setup(settings, core, context);
        // One of several: what each switches is their own
        mainWindow->sharedSession(true);
    }
#endif

    void setup(const Settings &settings,
               CoreEnvironment &core,
               ThreadContext &context) {
        screen = std::make_unique<BufferedScreen>(nativeScreen.get());
        screen->subscribe([this, &context](IScreen::EventListT list) {
            context.guiQueue().addTask([e = list, this] {
                handleEvents(e);
                if (medit::main::shouldQuit) {
                    return;
                }
            });
        });

        mainWindow = std::make_shared<MainWindow>(core, *screen, context);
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
                    quitMedit(mainWindow->env().context());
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

struct MainData {
    std::unique_ptr<CoreEnvironment> core;
    std::shared_ptr<IJobQueue> guiQueue;
    std::shared_ptr<IJobQueue> jobQueue;
    std::shared_ptr<ITimer> timer;
    std::shared_ptr<ITimer> guiLoopTimer;
    std::shared_ptr<ThreadContext> context;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<TcpServer> server;
#endif
    std::vector<std::unique_ptr<User>> users;

    MainData() = default; // Static initialization

    void start(const Settings &settings);

    void loop();

    void stop();

    void quit();
};

// Its defined publicly so that emscripten can keep it after the main function
// exits
std::unique_ptr<MainData> mainData;

void MainData::start(const Settings &settings) {
    jobQueue = std::make_shared<QueueType>();
    guiQueue = std::make_shared<QueueType>();
    timer = std::make_shared<TimerType>();

    context = std::make_shared<ThreadContext>(*jobQueue, *guiQueue, *timer);

    mainData->core = std::make_unique<CoreEnvironment>(*context, settings.file);

    registerDefaultPlugins(*core);
    core->plugins().sort();

    timer->start();
    jobQueue->start();

#ifndef __EMSCRIPTEN__
    if (settings.style == UiStyle::TcpServer) {
        server = std::make_unique<TcpServer>(settings.port);

        std::cout << "starting tcp server..." << std::endl;
        server->accept([this, settings](std::shared_ptr<IConnection> conn) {
            guiQueue->addTask([this, conn, settings] {
                users.push_back(
                    std::make_unique<User>(conn, *core, settings, *context));
            });
            std::cout << "client connected..." << std::endl;
        });
    }
    else
#endif
    {
        users.push_back(std::make_unique<User>(settings, *core, *context));
    }
}

void MainData::stop() {
    if (core) {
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
