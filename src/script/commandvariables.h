#pragma once

#include "files/variables.h"

class IEnvironment;

/// The project's variables (ProjectSettings::vars()) with the ones that
/// depend on the window: ${FILE}, the current editor's file.
Variables commandVariables(IEnvironment &env);
