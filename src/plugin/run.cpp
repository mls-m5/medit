#include "run.h"
#include "files/project.h"
#include "plugin/build.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "views/console.h"
#include "views/editor.h"

void run(std::shared_ptr<IEnvironment> env, bool clearConsole) {
#ifndef __EMSCRIPTEN__
    auto &project = env->project();

    if (project.settings().runCommand.empty()) {
        env->statusMessage(FString{"no run command specified..."});
        return;
    }

    const auto vars = commandVariables(*env);
    auto error = std::string{};
    auto runCommand = vars.expand(project.settings().runCommand, error);
    auto directory = std::filesystem::path{};
    if (error.empty()) {
        directory = project.settings().runDirectory(vars, error);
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
