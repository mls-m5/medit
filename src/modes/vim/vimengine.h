#pragma once

#include "meditfwd.h"
#include "modes/vim/vimparser.h"
#include "text/position.h"
#include <memory>
#include <optional>

/// Runs vim commands parsed by vim::Parser on an editor (see
/// docs/vim-review.md). Text, cursor and registers only: it works without a
/// main window.
namespace vim {

struct State;

/// A range a motion or text object covers for an operator.
struct Range {
    Position begin;
    Position end; ///< Exclusive (for linewise: the last line, inclusive)
    bool linewise = false;
};

/// Where `motion` (with `count` and `argument`) goes from `from`, or nothing
/// if it cannot go (vim beeps). `forOperator` for the few motions that
/// differ then (cw is ce, w stops at the end of the line).
std::optional<Position> motionTarget(Editor &editor,
                                     State &state,
                                     const Parsed &command,
                                     Position from,
                                     bool forOperator);

/// The range an operator acts on for `command` from the cursor.
std::optional<Range> operatorRange(Editor &editor,
                                   State &state,
                                   const Parsed &command);

/// Runs `command`. @return false if it could not be run (vim beeps).
bool run(std::shared_ptr<IEnvironment> env, const Parsed &command);

/// Tab and Shift+Tab in visual mode: the selected lines one step right or
/// left (indentUnit), the selection kept on its text.
void shiftSelection(Editor &editor, bool right);

/// Runs `command` in visual mode: a motion moves the cursor (the anchor
/// stays), an object selects, an operator acts on the selection (whole
/// lines if `linewise`) and ends visual mode.
bool runVisual(std::shared_ptr<IEnvironment> env,
               const Parsed &command,
               bool linewise);

} // namespace vim
