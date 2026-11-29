#pragma once

#include "text/position.h"
#include "text/trackedposition.h"
#include "views/editor.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

/// Where the cursor has been, for back and forward. The positions follow
/// edits of their buffers (see TrackedPosition) while the buffers are open.
struct JumpList {
    JumpList() = default;
    ~JumpList() = default;
    JumpList(const JumpList &) = delete;
    JumpList(JumpList &&) = delete;
    JumpList &operator=(const JumpList &) = delete;
    JumpList &operator=(JumpList &&) = delete;

    /// A place to go back or forward to.
    struct JumpPosition {
        std::weak_ptr<Editor> editor;
        std::filesystem::path path;
        Position pos;
    };

    void updatePosition(std::shared_ptr<Editor> currentEditor) {
        if (!_positions.empty()) {
            auto &p = currentPosition();

            auto cursorY = currentEditor->cursor().y();
            const auto y = p.pos.pos().y();
            if (p.path == currentEditor->path() && y <= cursorY + 1 &&
                y + 1 >= cursorY) {
                track(p, *currentEditor);
                return;
            }
        }

        ++_currentIndex;

        auto p = Entry{
            .editor = currentEditor,
            .path = currentEditor->path(),
            .pos = {}, // Set by track()
        };
        track(p, *currentEditor);

        if (_currentIndex < _positions.size()) {
            _positions.at(_currentIndex) = std::move(p);
        }
        else {
            _positions.push_back(std::move(p));

            while (_positions.size() > maxLength) {
                _positions.erase(_positions.begin());
                if (_currentIndex > 0) {
                    --_currentIndex;
                }
            }
        }
    }

    std::optional<JumpPosition> back() {
        if (_currentIndex <= 0) {
            return std::nullopt;
        }

        if (_positions.size() < 2) {
            return std::nullopt;
        }

        --_currentIndex;

        return at(_currentIndex);
    }

    std::optional<JumpPosition> forward() {
        if (_positions.empty() || _currentIndex >= _positions.size() - 1) {
            return std::nullopt;
        }

        ++_currentIndex;

        return at(_currentIndex);
    }

private:
    struct Entry {
        std::weak_ptr<Editor> editor;
        std::filesystem::path path;
        TrackedPosition pos; ///< Follows edits while its buffer exists
    };

    /// `entry` at the cursor of `editor`, in its buffer.
    static void track(Entry &entry, Editor &editor) {
        entry.pos = TrackedPosition{editor.buffer(), editor.cursor().pos()};
    }

    JumpPosition at(size_t index) const {
        auto &entry = _positions.at(index);
        return {entry.editor, entry.path, entry.pos.pos()};
    }

    Entry &currentPosition() {
        if (_positions.empty()) {
            return _positions.emplace_back();
        }

        if (_currentIndex >= _positions.size()) {
            _currentIndex = _positions.size() - 1;
        }

        return _positions.at(_currentIndex);
    }

    std::vector<Entry> _positions;
    size_t _currentIndex = 0;
    static constexpr size_t maxLength = 100;
};
