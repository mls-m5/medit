#pragma once

#include "text/bufferedit.h"
#include <cstddef>
#include <map>
#include <optional>
#include <vector>

class Buffer;

/// What a history item records. Every change to a buffer goes through the
/// history, also those that do not come from typing, so that the history can
/// later be shared, branched and rebased.
enum class HistoryKind {
    Edit,   // Typed or made by a command
    Reload, // Taken from the file on disk, replacing the buffer's text
    Merge,  // Taken from the file on disk, merged with unsaved changes
    Load,   // Marker: the buffer was loaded from its file
    Save,   // Marker: the buffer was saved to its file
};

/// What undoMajor and redoMajor did.
enum class UndoResult {
    Done,
    Nothing,  ///< Nothing of this user's to undo (or redo)
    Conflict, ///< Someone changed the text since: nothing was changed
};

class History {
public:
    History(Buffer &buffer)
        : _buffer{&buffer} {}

    /// The user whose edits these are (docs/collaboration-design.md, Undo
    /// per user): each user's undo takes back their own steps. Set while a
    /// user's keys are handled; 0 for edits nobody typed (a reload from
    /// disk). The GUI thread only.
    static size_t currentAuthor();
    class AuthorScope {
    public:
        explicit AuthorScope(size_t author);
        ~AuthorScope();
        AuthorScope(const AuthorScope &) = delete;
        AuthorScope &operator=(const AuthorScope &) = delete;

    private:
        size_t _previous;
    };

    struct Item {
        BufferEdit edit;
        long revision = {};

        bool isMajor = false;

        HistoryKind kind = HistoryKind::Edit;

        /// Who made it (currentAuthor() then)
        size_t author = 0;
        /// Undone by its author after others had edited: a later item (an
        /// inverse) takes it back. Not part of anyone's steps any more.
        bool undone = false;
        /// Such an inverse; part of no step either, but redo undoes it
        bool inverse = false;

        /// Markers record an event without changing the text; undo and redo
        /// pass over them.
        bool isMarker() const {
            return kind == HistoryKind::Load || kind == HistoryKind::Save;
        }

        void trim();
    };

    //! Add the last change to the history
    //! Replace this with a function that only takes the specific changes
    bool commit(BufferEdit edit);

    /// Records a marker (Load or Save) at the current state.
    void event(HistoryKind kind);

    /// Sets the kind of the edits committed after `revision`.
    void tagSince(long revision, HistoryKind kind);

    //! Remember that the last change was a change you might want to go back to
    void markMajor();

    /// The current author's last step. When it is the end of the history
    /// (always when editing alone), it is undone as by undo(); otherwise with
    /// new edits after the others' (refused when they changed its text).
    /// An edit nobody typed (a reload) at the end is undone first.
    UndoResult undoMajor();

    void undo();
    void redo();
    /// Redoes the edits of one major step, as undoMajor undid them.
    UndoResult redoMajor();

    //! If you do not want changes to go back any longer
    //! example for when loading a file
    void clear();

    long revision() {
        return _revision;
    }

    /// Oldest first.
    const std::vector<Item> &items() const {
        return _history;
    }

private:
    /// The last item that is not a marker, or null.
    Item *lastEdit();

    long _revision = 1;

    Buffer *_buffer = nullptr;

    std::vector<Item> _history;
    std::vector<Item> _redo;

    /// Steps undone after others' edits, by author: the revisions of their
    /// inverses, for redo
    std::map<size_t, std::vector<std::vector<long>>> _undoneAround;

    /// Takes back the items at `step` (indices, newest first) with new edits
    /// at the end, each moved past the later edits of other authors than
    /// `author`. @return the new items' revisions, or none when the text an
    /// item put there is not there any more (then nothing has changed)
    std::optional<std::vector<long>> undoAround(const std::vector<size_t> &step,
                                                size_t author,
                                                bool inverses);
    /// The author's last step: indices, newest first
    std::vector<size_t> lastStep(size_t author) const;

    friend RawBuffer;
};
