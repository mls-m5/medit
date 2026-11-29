#pragma once

#include "meditfwd.h"
#include <memory>

/// Starts the program in the debugger, or continues it if it is paused.
void debug(std::shared_ptr<IEnvironment> scope);

/// Sets or removes a breakpoint on the cursor's line, shown in the sign
/// column (also before the program runs).
void toggleBreakpoint(std::shared_ptr<IEnvironment> env);

/// The debugged program is running or paused (debug() continues it).
bool isDebugging();
