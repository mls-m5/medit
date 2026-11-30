#pragma once

#include "text/position.h"
#include <cstddef>
#include <functional>
#include <optional>
#include <string>

class Buffer;

/// Where a user of the session is (docs/collaboration-design.md, Users):
/// their current editor's buffer, cursor and selection.
struct PresenceState {
    const Buffer *buffer = nullptr;
    Position cursor;
    std::optional<Position> anchor; ///< The selection's other end
};

/// A user's window as the others see it, kept in CoreEnvironment
struct Presence {
    size_t user = 0;
    std::string name;
    std::function<PresenceState()> state;
    /// Draws their window again (another user moved)
    std::function<void()> redraw;
};
