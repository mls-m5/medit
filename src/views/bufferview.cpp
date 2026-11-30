#include "views/bufferview.h"
#include "core/profiler.h"
#include "files/extensions.h"
#include "screen/iscreen.h"
#include "syntax/palette.h"
#include "text/annotations.h"
#include "text/buffer.h"
#include "text/cursor.h"
#include "text/cursorrange.h"
#include "text/diagnostics.h"
#include "text/displaycolumns.h"
#include "text/fchar.h"
#include "text/fstring.h"
#include "views/iwindow.h"
#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/// A braille character with `count` dots (1 to 8, filled column by column),
/// for the number of errors in a part of the scroll indicator.
std::string brailleCount(size_t count) {
    // Dots 1, 2, 3, 7 (left column), then 4, 5, 6, 8.
    static constexpr unsigned bits[] = {
        0x01, 0x02, 0x04, 0x40, 0x08, 0x10, 0x20, 0x80};
    auto pattern = 0u;
    for (size_t i = 0; i < std::min<size_t>(count, 8); ++i) {
        pattern |= bits[i];
    }
    const auto codePoint = 0x2800u + pattern;
    // Three bytes of UTF-8 (U+2800 to U+28FF).
    auto ret = std::string{};
    ret += static_cast<char>(0xE0 | (codePoint >> 12));
    ret += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
    ret += static_cast<char>(0x80 | (codePoint & 0x3F));
    return ret;
}

size_t getLineNumWidth(size_t numLines) {
    size_t width = 0;
    while (numLines /= 10) {
        ++width;
    }
    return std::max<size_t>(width + 1, 2);
}

} // namespace

BufferView::~BufferView() {
    // The buffer may outlive this view: another window, another user of a
    // shared session, still has it open.
    if (_buffer) {
        unsubscribe();
    }
}

BufferView::BufferView(IView *parent, std::shared_ptr<Buffer> buffer)
    : ScrollView{parent}
    , _buffer(std::move(buffer)) {
    subscribeToBuffer();
    rewrapLines();
}

void BufferView::draw(IScreen &screen) {
    if (!visible()) {
        return;
    }
    PROFILE_FUNCTION();

    // The wrapping depends on the width of the line numbers.
    if (_numberWidth != wantedNumberWidth()) {
        rewrapLines();
    }
    auto &lines = _virtualLines;
    auto fillStr =
        FString{std::string(_numberWidth, ' '), Palette::lineNumbers};

    const auto maxWidth = static_cast<std::ptrdiff_t>(columnLimitShown());
    auto overSize = maxWidth == 0
                        ? std::ptrdiff_t{0}
                        : static_cast<std::ptrdiff_t>(width() + xScroll()) -
                              maxWidth -
                              static_cast<std::ptrdiff_t>(_numberWidth);
    auto overWidthFill = FString{};
    if (overSize > 0) {
        overWidthFill = FString{static_cast<std::size_t>(overSize),
                                FChar{' ', Palette::outside}};
    }

    const auto emptyRow =
        FString{width() > _numberWidth ? width() - _numberWidth : 0,
                FChar{' ', Palette::standard}};

    // The annotation of each visible buffer line (see annotationKind): one
    // pass over the diagnostics, not one per line.
    auto annotated = std::vector<const Diagnostics::Diagnostic *>{};
    if (height() > 0 && yScroll() < lines.size()) {
        const auto first = lines.at(yScroll()).lineNum;
        const auto last =
            lines.at(std::min(lines.size(), yScroll() + height()) - 1).lineNum;
        annotated.resize(last - first + 1, nullptr);
        for (auto &diagnostic : buffer().diagnostics().list()) {
            const auto line = static_cast<size_t>(diagnostic.range.begin.y());
            if (line < first || line > last) {
                continue;
            }
            auto &top = annotated.at(line - first);
            if (!top || annotationKind(diagnostic).priority >
                            annotationKind(*top).priority) {
                top = &diagnostic;
            }
        }
    }
    auto annotationAt = [&](size_t line) -> const Diagnostics::Diagnostic * {
        const auto first = lines.at(yScroll()).lineNum;
        return line >= first && line - first < annotated.size()
                   ? annotated.at(line - first)
                   : nullptr;
    };

    for (size_t ty = 0; ty < height(); ++ty) {
        auto l = ty + yScroll();
        if (l < lines.size()) {
            auto &vline = lines.at(l);
            // Of the buffer line, not the screen row (they differ when lines
            // wrap).
            const auto *annotation = annotationAt(vline.lineNum);
            const auto *kind =
                annotation ? &annotationKind(*annotation) : nullptr;

            // Columns, not characters: wide characters take two and tabs
            // reach the next tab stop.
            const auto indent = std::min(vline.indent, textWidth());
            auto line = visibleColumns(
                vline.text, xScroll(), textWidth() - indent, _tabWidth);
            if (kind && kind->lineFormat) {
                // The whole row, as the selection is drawn.
                for (auto &c : line) {
                    c.f = kind->lineFormat;
                }
                screen.draw(x() + _numberWidth,
                            y() + ty,
                            FString{textWidth(), FChar{' ', kind->lineFormat}});
            }

            if (overSize > 0 && !(kind && kind->lineFormat)) {
                screen.draw(x() + _numberWidth + maxWidth - xScroll(),
                            y() + ty,
                            overWidthFill);
            }

            screen.draw(x() + _numberWidth + indent, y() + ty, line);

            const auto lineColumns = textColumns(line);
            if (kind && kind->messageAtEnd && lineColumns + 2 < textWidth() &&
                vline.start == 0) {
                screen.draw(x() + _numberWidth + lineColumns + 2,
                            y() + ty,
                            visibleColumns(
                                FString{annotation->message, Palette::comment},
                                0,
                                textWidth() - lineColumns - 2));
            }

            if (_showLines && vline.start == 0) {
                const auto lineNum = vline.lineNum + 1;
                screen.draw(x(), y() + ty, fillStr);
                // The sign, in the column before the numbers.
                if (kind) {
                    screen.draw(
                        x(),
                        y() + ty,
                        FString{_asciiSigns ? kind->asciiSign : kind->sign,
                                kind->signFormat});
                }
                screen.draw(
                    x() + 1,
                    y() + ty,
                    FString{std::to_string(lineNum), Palette::lineNumbers});
            }
            else if (_showLines) {
                screen.draw(x(), y() + ty, fillStr); // A wrapped row.
            }
        }
        else {
            // Past the end: the text's background goes on down, without line
            // numbers (where they stop, the document does), and so does the
            // shading past the column limit.
            screen.draw(x(), y() + ty, fillStr);
            screen.draw(x() + _numberWidth, y() + ty, emptyRow);
            if (overSize > 0 && static_cast<size_t>(maxWidth) >= xScroll()) {
                screen.draw(x() + _numberWidth + maxWidth - xScroll(),
                            y() + ty,
                            overWidthFill);
            }
        }
    }

    // Ranges (search matches), the most important last, so that it is on
    // top.
    if (height() > 0 && yScroll() < lines.size()) {
        const auto first = lines.at(yScroll()).lineNum;
        const auto last =
            lines.at(std::min(lines.size(), yScroll() + height()) - 1).lineNum;
        auto ranges = std::vector<const Diagnostics::Diagnostic *>{};
        for (auto &diagnostic : buffer().diagnostics().list()) {
            const auto begin = static_cast<size_t>(diagnostic.range.begin.y());
            const auto end = static_cast<size_t>(diagnostic.range.end.y());
            if (annotationKind(diagnostic).rangeFormat && end >= first &&
                begin <= last) {
                ranges.push_back(&diagnostic);
            }
        }
        std::stable_sort(ranges.begin(), ranges.end(), [](auto *a, auto *b) {
            return annotationKind(*a).priority < annotationKind(*b).priority;
        });
        for (auto *range : ranges) {
            drawSpecial(screen,
                        CursorRange{Cursor{*_buffer, range->range.begin},
                                    Cursor{*_buffer, range->range.end}},
                        annotationKind(*range).rangeFormat);
        }
    }

    if (_showScrollbar) {
        drawScrollbar(screen);
    }
}

size_t BufferView::textWidth() const {
    const auto reserved = _numberWidth + (_showScrollbar ? 1 : 0);
    return width() > reserved ? width() - reserved : 0;
}

void BufferView::showScrollbar(bool value) {
    if (_showScrollbar != value) {
        _showScrollbar = value;
        rewrapLines();
    }
}

bool BufferView::isScrollbar(size_t screenX) const {
    return _showScrollbar && width() && screenX == x() + width() - 1;
}

void BufferView::scrollLines(int lines) {
    const auto total = _virtualLines.size();
    const auto maxScroll = total > height() ? total - height() : 0;
    auto value = static_cast<long>(yScroll()) - lines;
    value = std::clamp<long>(value, 0, static_cast<long>(maxScroll));
    yScroll(static_cast<size_t>(value));
}

void BufferView::scrollToScrollbarRow(size_t screenY) {
    const auto rows = height();
    const auto total = _virtualLines.size();
    if (!rows || total <= rows || screenY < y()) {
        return;
    }
    const auto row = std::min(screenY - y(), rows - 1);
    // The middle of the window at the part of the text the row stands for.
    const auto line = row * total / rows;
    const auto top = line > rows / 2 ? line - rows / 2 : 0;
    scroll(xScroll(), std::min(top, total - rows));
    if (auto w = window()) {
        w->triggerRedraw();
    }
}

void BufferView::drawScrollbar(IScreen &screen) const {
    const auto rows = height();
    if (!rows || !width()) {
        return;
    }
    const auto column = x() + width() - 1;
    const auto total = _virtualLines.size();
    if (total <= rows) {
        // All lines fit: the reserved column stays plain.
        for (size_t row = 0; row < rows; ++row) {
            screen.draw(column, y() + row, FString{" ", Palette::standard});
        }
        return;
    }

    // The thumb: as large a part of the track as the window is of the text.
    const auto thumbSize =
        std::max<size_t>(1, (rows * rows + total / 2) / total);
    const auto maxTop = total - rows;
    const auto thumbTop =
        (std::min(yScroll(), maxTop) * (rows - thumbSize) + maxTop / 2) /
        maxTop;

    // Errors per row of the track.
    auto errors = std::vector<size_t>(rows, 0);
    for (auto &diagnostic : _buffer->diagnostics().list()) {
        if (!annotationKind(diagnostic).inScrollbar) {
            continue;
        }
        const auto line = static_cast<size_t>(diagnostic.range.begin.y());
        if (line >= _virtualLineLookup.size()) {
            continue;
        }
        ++errors[_virtualLineLookup[line] * rows / total];
    }

    for (size_t row = 0; row < rows; ++row) {
        const auto onThumb = row >= thumbTop && row < thumbTop + thumbSize;
        if (errors[row]) {
            screen.draw(column,
                        y() + row,
                        FString{brailleCount(errors[row]),
                                onThumb ? Palette::scrollbarThumbError
                                        : Palette::scrollbarError});
        }
        else {
            screen.draw(column,
                        y() + row,
                        FString{" ",
                                onThumb ? Palette::scrollbarThumb
                                        : Palette::scrollbar});
        }
    }
}

void BufferView::drawSpecial(IScreen &screen,
                             const CursorRange &range,
                             FormatType f) const {
    PROFILE_FUNCTION();
    if (!visible()) {
        return;
    }

    const auto begin = range.begin().pos();
    const auto end = range.end().pos();
    const auto &bufferLines = _buffer->lines();

    for (size_t ty = 0; ty < height(); ++ty) {
        const auto l = ty + yScroll();
        if (l >= _virtualLines.size()) {
            break;
        }
        // A screen row shows a piece of a buffer line when wrapping.
        const auto &vline = _virtualLines.at(l);
        const auto lineNum = vline.lineNum;
        if (lineNum < begin.y() || lineNum > end.y()) {
            continue;
        }
        const auto pieceBegin = vline.start;
        const auto pieceEnd = vline.start + vline.text.size();
        // The selected columns of the buffer line; past its end the newline
        // is selected too.
        const auto selectedBegin = lineNum == begin.y() ? begin.x() : 0;
        const auto selectedEnd =
            lineNum == end.y() ? end.x() : std::numeric_limits<size_t>::max();
        const auto isLastPiece = lineNum >= bufferLines.size() ||
                                 pieceEnd >= bufferLines.at(lineNum).size();
        const auto hasNewline =
            isLastPiece && lineNum < end.y() && selectedBegin <= pieceEnd;

        auto line = FString{vline.text};
        bool isAffected = hasNewline;
        for (auto i = std::max(selectedBegin, pieceBegin);
             i < std::min(selectedEnd, pieceEnd);
             ++i) {
            line.at(i - pieceBegin).f = f;
            isAffected = true;
        }
        if (!isAffected) {
            continue;
        }
        if (hasNewline) {
            line += FString{" ", f};
        }
        // Clipped and scrolled like the text in draw().
        const auto indent = std::min(vline.indent, textWidth());
        const auto visibleLine =
            visibleColumns(line, xScroll(), textWidth() - indent, _tabWidth);
        if (!visibleLine.empty()) {
            screen.draw(x() + _numberWidth + indent, y() + ty, visibleLine);
        }
    }
}

Buffer &BufferView::buffer() {
    return *_buffer;
}

const Buffer &BufferView::buffer() const {
    return *_buffer;
}

void BufferView::buffer(std::shared_ptr<Buffer> buffer) {
    if (!buffer) {
        throw std::runtime_error{"trying to set buffer view buffer to nullptr"};
    }
    unsubscribe();
    _buffer = std::move(buffer);
    subscribeToBuffer();
    bufferChangedEvent();

    //    if (auto w = window()) { // Why does this not work?
    //        w->triggerRedraw();
    //    }
}

size_t BufferView::numberWidth() const {
    return _numberWidth;
}

void BufferView::columnLimit(size_t value) {
    if (_maxWrapLength != value) {
        _maxWrapLength = value;
        rewrapLines();
        if (auto w = window()) {
            w->triggerRedraw();
        }
    }
}

void BufferView::tabWidth(size_t value) {
    value = std::max<size_t>(value, 1);
    if (_tabWidth != value) {
        _tabWidth = value;
        rewrapLines();
        if (auto w = window()) {
            w->triggerRedraw();
        }
    }
}

void BufferView::showLines(bool value) {
    _showLines = value;
    _numberWidth = value * 3;
}

Position BufferView::screenPositionFromCursor(Position cursor) const {
    return cursorToScreen(cursor);
}

Cursor BufferView::cursorFromScreenPosition(Position pos) const {
    if (_virtualLines.empty()) {
        return {*_buffer};
    }

    auto local = localFromScreenPosition(pos);

    if (local.y() + 1 > _virtualLines.size()) {
        local.y(_virtualLines.size() - 1);
    }

    auto &vline = _virtualLines.at(local.y());

    // The character under the column (the first half of a wide one counts),
    // after the row's indentation.
    const auto column = local.x() > vline.indent ? local.x() - vline.indent : 0;
    const auto index = std::min(indexAtColumn(vline.text, column, _tabWidth),
                                vline.text.size());

    return {*_buffer, vline.start + index, vline.lineNum};
}

Position BufferView::localFromScreenPosition(Position pos) const {
    pos.x(pos.x() + xScroll());
    pos.y(pos.y() + yScroll());
    auto offsetX = _numberWidth + x();
    auto offsetY = y();
    offsetX = std::min(pos.x(), offsetX);
    offsetY = std::min(pos.y(), offsetY);
    return {pos.x() - offsetX, pos.y() - offsetY};
}

Position BufferView::cursorToScreen(Position pos) const {
    pos = cursorToLocal(pos);
    return {x() + _numberWidth + pos.x() - xScroll(),
            y() + pos.y() - yScroll()};
}

Position BufferView::cursorToLocal(Position pos) const {
    if (_virtualLineLookup.empty()) {
        return {0, 0};
    }

    auto y = std::min(pos.y(), _virtualLineLookup.size() - 1);

    auto virtualLineIndex = _virtualLineLookup.at(y);

    auto nextLine = _virtualLines.size();
    if (y + 1 < _virtualLineLookup.size()) {
        nextLine = _virtualLineLookup.at(y + 1);
    }

    for (size_t i = virtualLineIndex; i < nextLine; ++i) {
        auto &vline = _virtualLines.at(i);
        if (pos.x() >= vline.start) {
            virtualLineIndex = i;
        }
        else {
            break;
        }
    }

    auto &vline = _virtualLines.at(virtualLineIndex);

    return {vline.indent +
                columnOf(vline.text, pos.x() - vline.start, _tabWidth),
            virtualLineIndex};
}

bool BufferView::shouldWrap() const {
    auto path = _buffer->path();
    return isMarkdown(path) || isTextFile(path);
}

void BufferView::subscribeToBuffer() {
    _buffer->subscribe([this]() { bufferChangedEvent(); }, this);
}

void BufferView::unsubscribe() {
    _buffer->unsubscribe(this);
}

void BufferView::bufferChangedEvent() {
    rewrapLines();

    if (auto w = window()) {
        w->triggerRedraw();
    }
}

size_t BufferView::wantedNumberWidth() const {
    if (!_showLines) {
        return 0; // Search fields and text fields have no line numbers.
    }
    return getLineNumWidth(_buffer->lines().size()) + 2;
}

void BufferView::rewrapLines() {
    PROFILE_FUNCTION();
    _numberWidth = wantedNumberWidth();
    auto maxLineWidth = std::max<size_t>(textWidth(), 1);
    if (columnLimitShown()) {
        maxLineWidth = std::min(columnLimitShown(), maxLineWidth);
    }
    if (!shouldWrap()) {
        maxLineWidth = std::numeric_limits<size_t>::max();
    }

    _virtualLines.clear();
    _virtualLineLookup.clear();

    // Pieces of at most maxLineWidth columns, at least one character each.
    // Tab stops count from the start of each piece, as it is drawn.
    // The rows after the first keep the line's indentation, unless it
    // takes more than half of the width.
    auto splitLine = [&](FStringView str, size_t line) {
        auto lead = size_t{0};
        auto i = size_t{0};
        for (; i < str.size(); ++i) {
            const auto c = str.at(i).c;
            if (c != ' ' && c != '\t') {
                break;
            }
            lead += advance(c, lead, _tabWidth);
        }
        // A list item's text: "- ", "* ", "+ " or "12. " (a hanging indent).
        auto marker = i;
        while (marker < str.size() && str.at(marker).c >= '0' &&
               str.at(marker).c <= '9') {
            ++marker;
        }
        const auto isNumber =
            marker > i && marker < str.size() && str.at(marker).c == '.';
        if (isNumber) {
            ++marker;
        }
        else if (i < str.size() && (str.at(i).c == '-' || str.at(i).c == '*' ||
                                    str.at(i).c == '+')) {
            marker = i + 1;
        }
        if (marker > i && marker < str.size() && str.at(marker).c == ' ') {
            lead += marker - i + 1;
        }
        const auto indent = lead * 2 <= maxLineWidth ? lead : 0;
        for (size_t begin = 0; begin < str.size();) {
            const auto rowIndent = begin > 0 ? indent : 0;
            const auto room = maxLineWidth - rowIndent;
            auto end = begin;
            auto columns = size_t{0};
            while (end < str.size()) {
                const auto next = advance(str.at(end).c, columns, _tabWidth);
                if (end > begin && columns + next > room) {
                    break;
                }
                columns += next;
                ++end;
            }
            _virtualLines.push_back({
                .text = str.substr(begin, end - begin),
                .start = begin,
                .lineNum = line,
                .indent = rowIndent,
            });
            begin = end;
        }
    };

    auto &lines = _buffer->lines();
    for (size_t i = 0; i < lines.size(); ++i) {
        auto &line = lines.at(i);
        _virtualLineLookup.push_back(_virtualLines.size());
        // A character takes at most a tab stop's columns: shorter lines
        // need no counting.
        if (line.size() * std::max<size_t>(_tabWidth, 2) > maxLineWidth &&
            textColumns(line, _tabWidth) > maxLineWidth) {
            splitLine(line, i);
        }
        else {
            _virtualLines.push_back({
                .text = line,
                .start = 0,
                .lineNum = i,
                .indent = 0,
            });
        }
    }

    contentHeight(_virtualLines.size());
}

void BufferView::onResize(size_t oldWidth, size_t oldHeight) {
    if (oldWidth != width()) {
        rewrapLines();
    }
}
