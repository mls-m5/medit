#pragma once

#include "files/variables.h"
#include "script/ienvironment.h"

#include <functional>

/// The project's variables (ProjectSettings::vars()) with the ones that
/// depend on the window: ${FILE}, the current editor's file.
Variables commandVariables(IEnvironment &env);

/// Runs the project's build command in the console, after the configure
/// command if ${BUILD_DIR} has no CMakeCache.txt yet. `then` is called on the
/// gui thread with whether the build succeeded; it is not called when a build
/// is already running.
void build(std::shared_ptr<IEnvironment> env,
           std::function<void(bool succeeded)> then = {});

/// Runs the project's configure command in the console. `then` as for build().
void configure(std::shared_ptr<IEnvironment> env,
               std::function<void(bool succeeded)> then = {});

/// Runs the project's test command in the console.
void test(std::shared_ptr<IEnvironment> env);
