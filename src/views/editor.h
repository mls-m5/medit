#pragma once

#include "text/trackedposition.h"

#include "keys/ikeysink.h"
#include "meditfwd.h"
#include "text/cursor.h"
#include "text/cursorrange.h"
#include "text/formattype.h"
#include "views/bufferview.h"
#include <filesystem>

namespace vim {
struct State;
}
#include <memory>
#include <optional>
#include <vector>

class Editor : public View,
               public IKeySink,
               public std::enable_shared_from_this<Editor> {
public:
    Editor(IView *parent, std::shared_ptr<Buffer> buffer);
    ~Editor() override;

    Editor(const Editor &) = delete;
    Editor(Editor &&) = delete;
    Editor &operator=(const Editor &) = delete;
    Editor &operator=(Editor &&) = delete;

    void file(std::unique_ptr<IFile> file);

    IFile *file();

    std::filesystem::path path();

    void background(FormatType c);

    bool save();
    void load();

    void undo();
    void undoMajor();
    void redo();

    Buffer &buffer();

    void buffer(std::shared_ptr<Buffer> buffer);

    Cursor cursor() const;

    /// Cursor that is not fit into buffer. This could be used for example for
    /// preserving column when moving between lines
    EditorCursor virtualCursor();

    /// Convert from cursor positiono to screen position
    Position screenPositionFromCursor(Position editorPos) const;

    Cursor cursorFromScreenPosition(Position screenPos) const;

    //! @param deselect = true if you want to disable the selectionAnchor
    Cursor cursor(Cursor c, bool deselect = false);
    Cursor cursor(Position position);

    void selectionAnchor(Cursor cursor);
    std::optional<Cursor> selectionAnchor() const;

    void clearSelection();

    CursorRange selection();

    bool isBlockSelection() const;

    //! Set selection and make selection stay when moving cursor
    //! If you just want to move the cursor, use cursor(...) instead
    void selection(CursorRange range);

    /// Switches to `mode`. A switch ends an undo step, unless a change goes on

    /// in the new mode (cw: the delete and the insert are one step).

    void mode(std::shared_ptr<IMode> mode, bool endsUndoStep = true);

    IMode &mode();

    void showLines(bool value);

    /// See BufferView::showScrollbar.
    void showScrollbar(bool value);

    /// A title row above the text with the buffer's name (its path from
    /// `root`, or a view's title), shown only when the buffer has one: an
    /// unnamed buffer shows none.
    void showHeader(bool value, std::filesystem::path root = {});
    /// A button at the start of the title row (one character, e.g. ▸ for
    /// the sidebar); empty for none. The window handles clicks on it.
    void headerButton(std::string text) {
        _headerButton = std::move(text);
    }
    const std::string &headerButton() const {
        return _headerButton;
    }
    /// Whether the title row is shown now.
    bool hasHeader() {
        return _bufferView.y() > y();
    }

    /// What vim keeps for this editor across commands and modes.
    vim::State &vimState();

    /// The buffers this editor has shown, the current one first, then the
    /// most recent ones (for Ctrl+Tab).
    std::vector<std::shared_ptr<Buffer>> recentBuffers();

    /// The title row's text, empty if none is shown.
    std::string headerText();

    bool keyPress(std::shared_ptr<IEnvironment>) override;

    bool mouseDown(int x, int y) override;

    void updateCursor(IScreen &) const override;

    void draw(IScreen &) override;

    void height(size_t value) override;

    void width(size_t value) override;

    size_t width() const override;

    size_t height() const override;

    void x(size_t x) override;

    void y(size_t y) override;

    size_t x() const override;

    size_t y() const override;

    /// The view of the buffer (for its scroll position).
    BufferView &bufferView() {
        return _bufferView;
    }

    //! Make sure that the buffer with the cursor is scrolled so that the cursor
    //! is visible
    void fitCursor();

    /// The mouse wheel: scrolls `lines` rows up (positive) or down. The
    /// cursor stays where it is while it is visible, else it goes to the
    /// nearest visible line.
    void scrollLines(int lines);

    //! Fix the cursor, almost like the cursorops version, but this takes the
    //! poosibility of using the modes plus one attribute
    Cursor fix(Cursor) const;

    /// The cursor as stored, not fitted to the line.
    Cursor rawCursor() const;

    /// `from` moved `lines` lines down (negative: up), as j and k do. By
    /// column, the cursor keeps its screen column (wide characters and tabs
    /// counted) across lines, remembered until the cursor moves otherwise;
    /// by character it keeps its index on the line.
    Cursor moveVertically(Cursor from, long lines);

    void verticalByColumn(bool value) {
        _verticalByColumn = value;
        _wantedColumn.reset();
    }
    bool verticalByColumn() const {
        return _verticalByColumn;
    }

    /// Another user's cursor in this editor's buffer (a shared session),
    /// drawn under this editor's own selection
    struct OtherCursor {
        Position cursor;
        std::optional<Position> anchor;
        int colour = 0; ///< 0 to Palette::userColours - 1
        std::string name;
    };
    void otherCursors(std::vector<OtherCursor> others) {
        _others = std::move(others);
    }
    const std::vector<OtherCursor> &otherCursors() const {
        return _others;
    }
    void drawOtherCursors(IScreen &screen);

    /// Human mode rather than vim's as this editor's normal mode (see
    /// createNormalMode); set by its window, whose keymap it is.
    void human(bool value) {
        _human = value;
    }
    bool isHuman() const {
        return _human;
    }

    /// Close the buffer and open another buffer previously opened in editor
    /// @return true if another buffer was found and false if no other buffer
    /// existed
    bool closeBuffer();

    /// Used at startup to make so that the program does not wait at a blonk
    /// buffer if the user want to quit
    void removeEmptyUnsavedBufferHistory();

private:
    struct SavedState {
        std::weak_ptr<Buffer> buffer;
        Position pos;
        Position scroll;
    };

    void restoreState(SavedState state);

    BufferView _bufferView;
    bool _showHeader = false;
    std::string _headerButton;
    std::filesystem::path _headerRoot;
    /// Places the buffer view below the title row, if there is one.
    void placeBufferView();
    /// Tracked in the buffer, so they follow edits made by others (reloads,
    /// other editors on the same buffer, undo).
    TrackedPosition _cursor;
    std::optional<TrackedPosition> _selectionAnchor;
    /// Where the cursor was when the view was last fitted to it.
    Position _fittedCursor;
    bool _verticalByColumn = true;
    bool _human = false;
    std::vector<OtherCursor> _others;
    /// The column j and k keep, for the position they left the cursor at.
    std::optional<std::pair<Position, size_t>> _wantedColumn;
    std::shared_ptr<IMode> _mode;
    std::shared_ptr<vim::State> _vimState;
    FormatType _background = 1;

    std::vector<SavedState> _openedBuffers;
};
