#include "script/commandvariables.h"
#include "files/project.h"
#include "script/ienvironment.h"
#include "views/editor.h"

Variables commandVariables(IEnvironment &env) {
    auto vars = env.project().settings().vars();
    if (auto path = env.editor().path(); !path.empty()) {
        vars.set("FILE", path.string());
    }
    if (auto *target = env.project().currentTarget()) {
        vars.set("TARGET", target->name);
        vars.set("TARGET_PATH", target->command.front());
        if (!target->test.empty()) {
            vars.set("TEST", target->test);
        }
    }
    return vars;
}
