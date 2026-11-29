#include "run.h"
#include "files/cmakemodel.h"
#include "files/project.h"
#include "plugin/build.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "views/console.h"
#include "views/editor.h"

void run(std::shared_ptr<IEnvironment> env, bool clearConsole) {
#ifndef __EMSCRIPTEN__
    auto &project = env->project();

    const auto &settings = project.settings();
    const auto *target = project.currentTarget();
    if (settings.runCommand.empty() && !target) {
        env->statusMessage(
            FString{"no run command, and no run target (select_target)"});
        return;
    }

    const auto vars = commandVariables(*env);
    auto error = std::string{};
    auto runCommand = std::string{};
    auto directory = std::filesystem::path{};
    if (!settings.runCommand.empty()) {
        runCommand = vars.expand(settings.runCommand, error);
    }
    else {
        runCommand = shellCommandLine(target->command);
    }
    if (error.empty()) {
        directory = settings.runCommand.empty() && target &&
                            !target->workingDirectory.empty()
                        ? target->workingDirectory
                        : settings.runDirectory(vars, error);
    }
    if (!error.empty()) {
        env->console().buffer().pushBack("run: " + error);
        env->showConsole(true);
        return;
    }

    auto console = Console{
        .openingMessage =
            FString{"running application: ", Palette::comment} + runCommand,
        .command = Command::shell(runCommand, directory),
        .buffer = &env->console().buffer(),
        .shouldClear = clearConsole,
    };

    console.run(env);

#endif // __EMSCRIPTEN__
}
