#pragma once

#include "modes/imode.h"
#include <memory>

/// The mode editors are in: human mode when `human` (the window's keymap,
/// see MainWindow::isHuman), else vim's normal mode.
std::shared_ptr<IMode> createNormalMode(bool human);
