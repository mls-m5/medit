#include "rundebug.h"
#include "core/coreenvironment.h"
#include "core/ijobqueue.h"
#include "files/cmakemodel.h"
#include "files/project.h"
#include "plugin/build.h"
#include "plugin/idebugger.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/diagnostics.h"
#include "text/fstring.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <atomic>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

// Used to remove cursor when program exits
std::filesystem::path lastRunningPosition = {};

/// Set from the debugger's thread.
std::atomic<bool> debugging = false;

} // namespace

namespace {

/// Shows the debugger's breakpoints as annotations in their files.
void connectBreakpoints(std::shared_ptr<IEnvironment> env) {
    auto debugger = env->core().debugger();
    if (!debugger) {
        return;
    }
    auto breakpointCallback =
        [wenv = env->weak_from_this()](const BreakpointList &infos) {
            auto env = wenv.lock();
            if (!env) {
                return; // medit is closing.
            }
            /// Todo create some indicator
            env->context().guiQueue().addTask([infos = std::move(infos), env] {
                for (auto &it : infos) {
                    constexpr auto diagnosticName = "debugger";
                    auto d = std::vector<Diagnostics::Diagnostic>{};

                    for (auto &info : it.second) {
                        d.push_back({
                            .type = DiagnosticType::Breakpoint,
                            .source = diagnosticName,
                            .message = "breakpoint ",
                            .range = {.begin = {0, info.lineNumber},
                                      .end = {1, info.lineNumber}},
                        });
                    }

                    env->core().files().publishDiagnostics(
                        it.first, diagnosticName, std::move(d));
                }
            });
        };

    debugger->breakpointListCallback(breakpointCallback);
}

} // namespace

void toggleBreakpoint(std::shared_ptr<IEnvironment> env) {
    auto debugger = env->core().debugger();
    if (!debugger) {
        env->statusMessage(FString{"no debugger for this project"});
        return;
    }
    // Shown also before the program runs.
    connectBreakpoints(env);
    auto source = SourceLocation{};
    source.path = env->editor().path();
    source.position = env->editor().cursor().pos();
    debugger->toggleBreakpoint(source);
}

bool isDebugging() {
    return debugging;
}

void debug(std::shared_ptr<IEnvironment> env) {
    auto debugger = env->core().debugger();

    env->showConsole(true);

    auto print = [wenv = env->weak_from_this()](std::string_view str) {
        auto env = wenv.lock();
        if (!env) {
            return; // medit is closing.
        }
        env->context().guiQueue().addTask([env, str = std::string{str}] {
            env->console().buffer().pushBack(str);
            auto cursor = env->console().buffer().end();
            cursor.x(0);
            env->console().cursor(cursor);
        });
    };
    auto printDebug = [wenv = env->weak_from_this()](std::string_view str) {
        auto env = wenv.lock();
        if (!env) {
            return; // medit is closing.
        }
        env->context().guiQueue().addTask([env, str = std::string{str}] {
            env->console().buffer().pushBack(FString{str, Palette::comment});
            auto cursor = env->console().buffer().end();
            //            cursor.x(0);
            //            env->console().cursor(cursor);
        });
    };

    auto statusMessage = [wenv = env->weak_from_this()](std::string_view str) {
        auto env = wenv.lock();
        if (!env) {
            return; // medit is closing.
        }
        env->context().guiQueue().addTask([env, str = std::string{str}] {
            env->statusMessage(FString{str});
        });
    };

    static constexpr auto runningDebuggerName = "running-debugger-name";

    auto stateCallback = [wenv = env->weak_from_this()](DebuggerState state) {
        debugging = state.state != DebuggerState::Stopped;
        auto env = wenv.lock();
        if (!env) {
            return; // medit is closing.
        }
        if (state.state == DebuggerState::Running) {
            return;
            env->statusMessage(FString{"running application"});
        }

        if (!lastRunningPosition.empty()) {
            env->context().guiQueue().addTask([env] {
                env->core().files().publishDiagnostics(
                    lastRunningPosition, runningDebuggerName, {});
            });
        }

        if (state.state == DebuggerState::Stopped) {
            return;
            env->statusMessage(FString{"running application"});
        }

        env->context().guiQueue().addTask([state, env] {
            env->mainWindow().open(state.location.path,
                                   state.location.position.x(),
                                   state.location.position.y());

            auto d = std::vector<Diagnostics::Diagnostic>{};
            d.push_back(Diagnostics::Diagnostic{
                .type = DiagnosticType::RunningPosition,
                .source = runningDebuggerName,
                .message = "Paused position",
                .range = {.begin = state.location.position,
                          .end = state.location.position},
            });
            env->core().files().publishDiagnostics(
                state.location.path, runningDebuggerName, std::move(d));
            lastRunningPosition = state.location.path;
        });
    };

    if (!debugger) {
        print("no debugger found");
        return;
    }

    {
        const auto &settings = env->project().settings();
        const auto vars = commandVariables(*env);
        auto error = std::string{};
        // The current run target, unless debug.command is set.
        const auto *target = env->project().currentTarget();
        const auto fromTarget = settings.debug.command.empty() && target;
        auto command = fromTarget ? shellCommandLine(target->command)
                                  : vars.expand(settings.debug.command, error);
        auto directory = std::filesystem::path{};
        if (error.empty()) {
            directory = fromTarget && settings.debug.workingDir.empty() &&
                                !target->workingDirectory.empty()
                            ? target->workingDirectory
                            : settings.debugWorkingDirectory(vars, error);
        }
        if (!error.empty()) {
            print("debug: " + error);
            return;
        }
        debugger->command(command);
        debugger->workingDirectory(directory);
    }
    debugger->applicationOutputCallback(print);
    debugger->debuggerOutputCallback(printDebug);
    debugger->gdbStatusCallback(statusMessage);
    debugger->stateCallback(stateCallback);
    connectBreakpoints(env);

    debugger->run();
}
