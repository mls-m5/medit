#pragma once

#include "keys/event.h"
#include <optional>
#include <string_view>

/// What a browser's key is in medit, from KeyboardEvent.key and its
/// modifiers: a key event, or nothing when the key types text (which comes
/// through the screen's text field, so that IME and phone keyboards work) or
/// is a modifier on its own. As the SDL screen gives them: Ctrl and Alt with
/// a character are a KeyCombination with the character in upper case;
/// Shift only with Tab and F8.
std::optional<KeyEvent> browserKey(std::string_view key,
                                   bool ctrl,
                                   bool alt,
                                   bool shift);
