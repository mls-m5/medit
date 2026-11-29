#pragma once

#include "meditfwd.h"
#include <memory>

/// Starts the program in the debugger, or continues it if it is paused.
void debug(std::shared_ptr<IEnvironment> scope);

/// The debugged program is running or paused (debug() continues it).
bool isDebugging();
