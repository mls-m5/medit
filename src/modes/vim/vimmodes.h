#pragma once

#include "keys/event.h"
#include "meditfwd.h"
#include <memory>

/// The modes that run vim's commands through vim::Parser and the engine
/// (see docs/vim-review.md).
namespace vim {

std::shared_ptr<IMode> createVimNormalMode();
/// Insert mode, recording what is typed for `.` and a count (2iX<esc>).
std::shared_ptr<IMode> createVimInsertMode();
/// Visual mode; linewise for V.
std::shared_ptr<IMode> createVimVisualMode(bool linewise);

/// Types `key` as insert mode does (text, Enter, Backspace), for repeating
/// an insert.
void typeInInsert(Editor &editor, const KeyEvent &key);
/// Ends an insert: types it count - 1 more times, moves the cursor left
/// and goes back to normal mode.
void finishInsert(Editor &editor);

} // namespace vim
