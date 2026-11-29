#pragma once

#include "files/variables.h"

class IEnvironment;

/// The project's variables (ProjectSettings::vars()) with the ones that
/// depend on the window: ${FILE}, the current editor's file, and ${TARGET},
/// ${TARGET_PATH} and ${TEST} of the current run target.
Variables commandVariables(IEnvironment &env);
