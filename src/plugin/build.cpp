#include "plugin/build.h"
#include "files/cmakemodel.h"
#include "files/project.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "views/console.h"
#include "views/editor.h"
#include <filesystem>

namespace {

/// A build or configure is running; a second one is refused.
bool isBuilding = false;

/// Expands `command` and runs it in `directory`, in the console, with
/// `title` before it. `then` gets whether it succeeded (also if it could not
/// start). Clears the console first if `clear`.
void runInConsole(std::shared_ptr<IEnvironment> env,
                  const std::string &title,
                  const std::string &command,
                  const std::filesystem::path &directory,
                  bool clear,
                  std::function<void(bool)> then) {
#ifndef __EMSCRIPTEN__
    auto error = std::string{};
    auto expanded = commandVariables(*env).expand(command, error);
    if (!error.empty()) {
        env->console().buffer().pushBack(title + ": " + error);
        env->showConsole(true);
        if (then) {
            then(false);
        }
        return;
    }

    auto console = Console{
        .openingMessage =
            FString{title + ": ", Palette::comment} + FString{expanded},
        .command = Command::shell(expanded, directory),
        .buffer = &env->console().buffer(),
        .callback =
            [then](int exitCode) {
                if (then) {
                    then(exitCode == 0);
                }
            },
        .shouldClear = clear,
    };
    console.run(env);
#endif
}

/// The build itself, after configuring if needed.
[[maybe_unused]] void runBuild(std::shared_ptr<IEnvironment> env,
              bool clear,
              std::function<void(bool)> then) {
    const auto &settings = env->project().settings();
    runInConsole(env,
                 "building",
                 settings.buildCommand,
                 settings.root,
                 clear,
                 [then, weak = std::weak_ptr{env}](bool succeeded) {
                     isBuilding = false;
                     if (auto env = weak.lock()) {
                         // A new test or program may be there.
                         env->project().refreshRunTargets();
                     }
                     if (then) {
                         then(succeeded);
                     }
                 });
}

/// The File API query for the targets, before CMake configures.
[[maybe_unused]] void queryTargets(IEnvironment &env) {
    auto error = std::string{};
    const auto &settings = env.project().settings();
    const auto buildDir =
        commandVariables(env).expandPath("${BUILD_DIR}", settings.root, error);
    if (error.empty() && !buildDir.empty()) {
        if (auto e = writeCMakeQuery(buildDir); !e.empty()) {
            env.console().buffer().pushBack(e);
        }
    }
}

} // namespace

void build(std::shared_ptr<IEnvironment> env, std::function<void(bool)> then) {
#ifndef __EMSCRIPTEN__
    if (isBuilding) {
        env->statusMessage(FString{"already building..."});
        return;
    }

    const auto &settings = env->project().settings();
    if (settings.buildCommand.empty()) {
        env->console().buffer().pushBack("no build command specified. "
                                         "Aborting");
        if (then) {
            then(true); // Nothing to build.
        }
        return;
    }
    isBuilding = true;

    // A new build directory is configured first.
    auto error = std::string{};
    const auto buildDir =
        commandVariables(*env).expandPath("${BUILD_DIR}", settings.root, error);
    auto code = std::error_code{};
    if (!settings.configureCommand.empty() && error.empty() &&
        !std::filesystem::exists(buildDir / "CMakeCache.txt", code)) {
        auto weak = std::weak_ptr{env};
        queryTargets(*env);
        runInConsole(env,
                     "configuring",
                     settings.configureCommand,
                     settings.root,
                     true,
                     [weak, then](bool succeeded) {
                         auto env = weak.lock();
                         if (!env || !succeeded) {
                             isBuilding = false;
                             if (then) {
                                 then(false);
                             }
                             return;
                         }
                         runBuild(env, false, then);
                     });
        return;
    }
    runBuild(env, true, then);
#endif
}

void configure(std::shared_ptr<IEnvironment> env,
               std::function<void(bool)> then) {
#ifndef __EMSCRIPTEN__
    if (isBuilding) {
        env->statusMessage(FString{"already building..."});
        return;
    }
    const auto &settings = env->project().settings();
    if (settings.configureCommand.empty()) {
        env->statusMessage(FString{"no configure command specified"});
        return;
    }
    isBuilding = true;
    queryTargets(*env);
    runInConsole(env,
                 "configuring",
                 settings.configureCommand,
                 settings.root,
                 true,
                 [then, weak = std::weak_ptr{env}](bool succeeded) {
                     isBuilding = false;
                     if (auto env = weak.lock()) {
                         env->project().refreshRunTargets();
                     }
                     if (then) {
                         then(succeeded);
                     }
                 });
#endif
}

void test(std::shared_ptr<IEnvironment> env) {
#ifndef __EMSCRIPTEN__
    const auto &settings = env->project().settings();
    if (settings.testCommand.empty()) {
        env->statusMessage(FString{"no test command specified"});
        return;
    }
    runInConsole(env, "testing", settings.testCommand, settings.root, true, {});
#endif
}

namespace {

/// `text` matched literally in a ctest -R regular expression.
[[maybe_unused]] std::string regexEscaped(const std::string &text) {
    auto ret = std::string{};
    for (char c : text) {
        if (std::string_view{".[]()*+?^$|\\{}"}.find(c) !=
            std::string_view::npos) {
            ret += '\\';
        }
        ret += c;
    }
    return ret;
}

} // namespace

void testCurrent(std::shared_ptr<IEnvironment> env) {
#ifndef __EMSCRIPTEN__
    auto &project = env->project();
    const auto *target = project.currentTarget();
    if (!target || target->kind == RunTarget::Executable) {
        env->statusMessage(FString{"no test selected (select_target)"});
        return;
    }
    const auto &settings = project.settings();
    if (target->kind == RunTarget::Test) {
        // Through ctest, so that the test's properties apply.
        auto command =
            std::string{"ctest --test-dir \"${BUILD_DIR}\" "
                        "--output-on-failure -R "} +
            shellCommandLine({"^" + regexEscaped(target->test) + "$"});
        runInConsole(env, "testing", command, settings.root, true, {});
        return;
    }
    // A suite or a case: the program itself, with its arguments.
    auto error = std::string{};
    auto directory = target->workingDirectory;
    if (directory.empty()) {
        directory = settings.workingDirectory(commandVariables(*env), error);
    }
    if (!error.empty()) {
        env->console().buffer().pushBack("test: " + error);
        return;
    }
    // Escaped, so that the program's arguments are not expanded.
    auto command = shellCommandLine(target->command);
    auto escaped = std::string{};
    for (size_t i = 0; i < command.size(); ++i) {
        if (command.compare(i, 2, "${") == 0) {
            escaped += '$';
        }
        escaped += command[i];
    }
    runInConsole(env, "testing", escaped, directory, true, {});
#endif
}
