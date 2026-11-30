#include "text/history.h"
#include "bufferedit.h"
#include "text/buffer.h"
#include "text/cursorrangeops.h"
#include <algorithm>

namespace {

size_t author = 0;

} // namespace

size_t History::currentAuthor() {
    return author;
}

History::AuthorScope::AuthorScope(size_t author)
    : _previous{::author} {
    ::author = author;
}

History::AuthorScope::~AuthorScope() {
    ::author = _previous;
}

bool History::commit(BufferEdit edit) {
    edit.trim();

    if (edit.empty()) {
        return false;
    }

    _history.push_back({
        .edit = std::move(edit),
        .revision = ++_revision,
        .author = author,
    });

    _redo.clear();
    _undoneAround.erase(author); // A new edit: nothing of theirs to redo

    return true;
}

void History::event(HistoryKind kind) {
    _history.push_back({
        .edit = BufferEdit{{}, {}, Cursor{*_buffer}},
        .revision = _revision,
        .kind = kind,
        .author = author,
    });
}

void History::tagSince(long revision, HistoryKind kind) {
    for (auto it = _history.rbegin();
         it != _history.rend() && it->revision > revision;
         ++it) {
        if (!it->isMarker()) {
            it->kind = kind;
        }
    }
}

History::Item *History::lastEdit() {
    for (auto it = _history.rbegin(); it != _history.rend(); ++it) {
        if (!it->isMarker()) {
            return &*it;
        }
    }
    return nullptr;
}

void History::markMajor() {
    // The current author's last edit: others may have edited since.
    for (auto it = _history.rbegin(); it != _history.rend(); ++it) {
        if (!it->isMarker() && it->author == author) {
            it->isMajor = true;
            return;
        }
    }
}

std::vector<size_t> History::lastStep(size_t who) const {
    auto step = std::vector<size_t>{};
    for (size_t i = _history.size(); i-- > 0;) {
        auto &item = _history.at(i);
        if (item.isMarker() || item.author != who || item.undone ||
            item.inverse) {
            continue;
        }
        if (!step.empty() && item.isMajor) {
            break; // The end of the step before
        }
        step.push_back(i);
    }
    return step;
}

UndoResult History::undoMajor() {
    auto *last = lastEdit();
    if (!last) {
        return UndoResult::Nothing;
    }
    // An edit nobody typed (a reload) at the end is undone by anyone, as
    // before; otherwise the current author's own.
    const auto who = last->author == 0 ? size_t{0} : author;
    const auto step = lastStep(who);
    if (step.empty()) {
        return UndoResult::Nothing;
    }
    const auto first = step.back();
    const auto alone =
        std::none_of(_history.begin() + static_cast<long>(first),
                     _history.end(),
                     [who](const Item &item) {
                         return !item.isMarker() && item.author != who;
                     });
    if (alone) {
        // As always: back to where the step began
        while (auto *edit = lastEdit()) {
            if (edit - _history.data() < static_cast<long>(first)) {
                break;
            }
            undo();
        }
        return UndoResult::Done;
    }

    auto inverses = undoAround(step, who, false);
    if (!inverses) {
        return UndoResult::Conflict;
    }
    _undoneAround[who].push_back(std::move(*inverses));
    return UndoResult::Done;
}

std::optional<std::vector<long>> History::undoAround(
    const std::vector<size_t> &step, size_t who, bool inverses) {
    auto applied = std::vector<BufferEdit>{};
    auto rollBack = [&] {
        for (auto it = applied.rbegin(); it != applied.rend(); ++it) {
            _buffer->applyWithoutHistory(revert(*it));
        }
    };
    for (auto index : step) {
        auto inverse = revert(_history.at(index).edit);
        auto position = inverse.position.pos();
        for (size_t later = index + 1; later < _history.size(); ++later) {
            auto &item = _history.at(later);
            if (!item.isMarker() && item.author != who) {
                position = movePosition(position, item.edit);
            }
        }
        // What the item put there must still be there, unchanged
        auto end = position;
        for (auto &c : inverse.from) {
            end = c == '\n' ? Position{0, end.y() + 1}
                            : Position{end.x() + 1, end.y()};
        }
        const auto &lines = _buffer->lines();
        auto inside = [&](Position p) {
            return p.y() < lines.size() && p.x() <= lines.at(p.y()).size();
        };
        if (!inside(position) || !inside(end) ||
            content(CursorRange{*_buffer, position, end}) != inverse.from) {
            rollBack();
            return std::nullopt;
        }
        inverse.position = Cursor{*_buffer, position};
        _buffer->applyWithoutHistory(inverse);
        applied.push_back(std::move(inverse));
    }

    // Recorded as the author's, after the others'
    auto revisions = std::vector<long>{};
    for (auto index : step) {
        _history.at(index).undone = true;
    }
    for (auto &edit : applied) {
        _history.push_back({
            .edit = std::move(edit),
            .revision = ++_revision,
            .author = who,
            .inverse = !inverses,
        });
        revisions.push_back(_revision);
    }
    if (!_history.empty()) {
        _history.back().isMajor = true;
    }
    return revisions;
}

void History::undo() {
    if (!lastEdit()) {
        return;
    }

    // Markers after the edit go with it, so redo puts them back after it.
    while (_history.back().isMarker()) {
        _redo.push_back(std::move(_history.back()));
        _history.pop_back();
    }

    auto edit = revert(_history.back().edit);

    _buffer->applyWithoutHistory(edit);

    _redo.push_back(std::move(_history.back()));
    _history.pop_back();

    ++_revision;
}

void History::redo() {
    if (_redo.empty()) {
        return;
    }

    _buffer->applyWithoutHistory(_redo.back().edit);

    _history.push_back(std::move(_redo.back()));
    _redo.pop_back();

    // The markers that were undone with this edit.
    while (!_redo.empty() && _redo.back().isMarker()) {
        _history.push_back(std::move(_redo.back()));
        _redo.pop_back();
    }

    ++_revision;
}

UndoResult History::redoMajor() {
    // Undone after others' edits: its inverses are taken back the same way
    if (auto found = _undoneAround.find(author);
        found != _undoneAround.end() && !found->second.empty()) {
        auto step = std::vector<size_t>{};
        for (auto revision : found->second.back()) {
            for (size_t i = 0; i < _history.size(); ++i) {
                if (_history.at(i).revision == revision &&
                    !_history.at(i).isMarker()) {
                    step.insert(step.begin(), i); // Newest first
                }
            }
        }
        if (step.empty()) {
            found->second.pop_back();
            return UndoResult::Nothing;
        }
        if (!undoAround(step, author, true)) {
            return UndoResult::Conflict;
        }
        found->second.pop_back();
        return UndoResult::Done;
    }
    if (_redo.empty()) {
        return UndoResult::Nothing;
    }
    // The edits of one major step: up to the one that was marked major.
    while (!_redo.empty()) {
        redo();
        if (auto *item = lastEdit(); item && item->isMajor) {
            break;
        }
    }
    return UndoResult::Done;
}

void History::clear() {
    _history.clear();
    _redo.clear();
}
