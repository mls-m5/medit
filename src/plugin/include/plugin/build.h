#pragma once

#include "script/commandvariables.h"
#include "script/ienvironment.h"

#include <functional>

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

/// Runs the current run target if it is a test: a ctest test through
/// ctest, a suite or a case as its program with arguments. Not built first.
void testCurrent(std::shared_ptr<IEnvironment> env);
