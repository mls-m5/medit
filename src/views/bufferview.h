#pragma once

#include "text/displaycolumns.h"

#include "meditfwd.h"
#include "text/formattype.h"
#include "text/fstringview.h"
#include "views/scrollview.h"
#include <memory>
#include <vector>

class BufferView : public ScrollView {
public:
    BufferView(IView *parent, std::shared_ptr<Buffer> buffer);
    ~BufferView() override;

    BufferView(const BufferView &) = delete;
    BufferView(BufferView &&) = delete;
    BufferView &operator=(const BufferView &) = delete;
    BufferView &operator=(BufferView &&) = delete;

    void draw(IScreen &) override;

    void drawSpecial(IScreen &, const CursorRange &range, FormatType f) const;

    Buffer &buffer();

    const Buffer &buffer() const;

    void buffer(std::shared_ptr<Buffer> buffer);

    size_t numberWidth() const;

    void showLines(bool value);
    bool showLines() const {
        return _showLines;
    }

    /// Columns between tab stops.
    void tabWidth(size_t);
    size_t tabWidth() const {
        return _tabWidth;
    }

    /// The column after which the text area is shaded and long lines wrap
    /// (80); 0 for none (lines wrap at the edge).
    void columnLimit(size_t);
    size_t columnLimit() const {
        return _maxWrapLength;
    }
    /// The limit as it applies: only to text with line numbers, not to text
    /// fields and lists (popups, the console).
    size_t columnLimitShown() const {
        return _showLines ? _maxWrapLength : 0;
    }

    /// A one-column scroll indicator at the right edge, with marks for lines
    /// with errors. The column is reserved while it is shown, also when all
    /// lines fit, so that lines do not rewrap when the text grows.
    void showScrollbar(bool value);

    /// Signs as letters (E, W, B, >) instead of symbols, for terminals that
    /// draw the symbols two columns wide ("signs": "ascii").
    void asciiSigns(bool value) {
        _asciiSigns = value;
    }

    /// Whether `screenX` (in window coordinates) is the scroll indicator's
    /// column.
    bool isScrollbar(size_t screenX) const;

    /// Scrolls so that the part of the text at `screenY` (window
    /// coordinates) on the indicator is shown.
    void scrollToScrollbarRow(size_t screenY);

    /// Scrolls `lines` rows up (positive) or down (negative), at most until
    /// the last row is at the bottom.
    void scrollLines(int lines);

    Position screenPositionFromCursor(Position cursor) const;

    Cursor cursorFromScreenPosition(Position screenPosition) const;
    Position localFromScreenPosition(Position pos) const;

    /// Convert a cursors position to a position on the screen
    Position cursorToScreen(Position) const;

    /// Convert a cursor to a position local to the origin of the scroll view
    Position cursorToLocal(Position) const;

    bool shouldWrap() const;

private:
    void subscribeToBuffer();

    void unsubscribe();

    void bufferChangedEvent();

    void rewrapLines();

    /// The columns for the line numbers, given the buffer's line count.
    size_t wantedNumberWidth() const;

    void drawScrollbar(IScreen &) const;

    /// Columns for text: the width without line numbers and the indicator.
    size_t textWidth() const;

    void onResize(size_t oldWidth, size_t oldHeight) override;

    std::shared_ptr<Buffer> _buffer;

    struct VirtualLine {
        FStringView text;
        size_t start = 0;
        size_t lineNum = 0;
        /// Columns before the text: a wrapped row keeps its line's
        /// indentation.
        size_t indent = 0;
    };

    std::vector<VirtualLine> _virtualLines;
    std::vector<size_t> _virtualLineLookup;

    size_t _tabWidth = defaultTabWidth;
    bool _showLines = false;
    bool _showScrollbar = false;
    bool _asciiSigns = false;
    size_t _numberWidth = 3;
    //    bool _shouldWrap = false;
    size_t _maxWrapLength = 80;
};
