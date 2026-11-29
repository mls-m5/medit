#include "script/commandvariables.h"
#include "files/project.h"
#include "script/ienvironment.h"
#include "views/editor.h"

Variables commandVariables(IEnvironment &env) {
    auto vars = env.project().settings().vars();
    if (auto path = env.editor().path(); !path.empty()) {
        vars.set("FILE", path.string());
    }
    return vars;
}
