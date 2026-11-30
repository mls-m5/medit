#pragma once

#include "modes/imode.h"
#include <memory>

/// "Human" mode: an ordinary editor's way, the opposite of vim's. Typing
/// types, medit's shortcuts apply, Escape only drops the selection. One undo
/// step for each word typed.
std::shared_ptr<IMode> createHumanMode();

/// The "keymap" setting: human mode (true) or vim (false, the default) as
/// the mode editors are in (see createNormalMode).
bool isHumanKeymap();
void humanKeymap(bool value);
