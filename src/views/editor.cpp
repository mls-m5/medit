#include "views/editor.h"
#include "files/ifile.h"
#include "files/memoryfile.h"
#include "files/unsavablefile.h"
#include "modes/imode.h"
#include "modes/normalmode.h"
#include "modes/vim/vimstate.h"
#include "screen/draw.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/displaycolumns.h"
#include "views/editorcursor.h"
#include "views/iwindow.h"
#include <algorithm>
#include <optional>
#include <stdexcept>

Editor::~Editor() = default;

Editor::Editor(IView *parent, std::shared_ptr<Buffer> buffer)
    : View{parent}
    , _bufferView(parent, std::move(buffer))
    , _cursor(_bufferView.buffer(), {})
    , _mode(createNormalMode(false)) {} // The window sets its own keymap

IFile *Editor::file() {
    return buffer().file();
}

std::filesystem::path Editor::path() {
    return buffer().path();
}

void Editor::background(FormatType c) {
    _background = c;
}

bool Editor::save() {
    return buffer().save();
}

void Editor::load() {
    buffer().load();
}

void Editor::undo() {
    buffer().history().undo();
}

vim::State &Editor::vimState() {
    if (!_vimState) {
        _vimState = std::make_shared<vim::State>();
    }
    return *_vimState;
}

UndoResult Editor::undoMajor() {
    return buffer().history().undoMajor();
}

void Editor::redo() {
    buffer().history().redo();
}

Buffer &Editor::buffer() {
    return _bufferView.buffer();
}

void Editor::buffer(std::shared_ptr<Buffer> buffer) {
    if (!buffer) {
        throw std::runtime_error{"Trying to set editor buffer to null"};
    }

    std::optional<SavedState> foundState;
    for (auto it = _openedBuffers.begin(); it != _openedBuffers.end();) {
        auto ptr = it->buffer.lock();
        if (!ptr) {
            it = _openedBuffers.erase(it);
        }
        else if (ptr == buffer) {
            foundState = std::move(*it);
            it = _openedBuffers.erase(it);
        }
        else {
            ++it;
        }
    }

    // The buffer it showed is the most recent one now, also when going back
    // to one shown before (see recentBuffers()).
    if (&_bufferView.buffer() != buffer.get()) {
        _openedBuffers.push_back(
            {_bufferView.buffer().weak_from_this(),
             _cursor.pos(),
             {_bufferView.xScroll(), _bufferView.yScroll()}});
    }

    if (foundState) {
        restoreState(*foundState);
        placeBufferView();
        return;
    }

    _cursor = TrackedPosition{*buffer, {}};
    _selectionAnchor.reset();
    _bufferView.scroll(0, 0);
    _bufferView.buffer(std::move(buffer));
    placeBufferView();
}

std::vector<std::shared_ptr<Buffer>> Editor::recentBuffers() {
    auto ret = std::vector<std::shared_ptr<Buffer>>{};
    ret.push_back(buffer().shared_from_this());
    for (auto it = _openedBuffers.rbegin(); it != _openedBuffers.rend(); ++it) {
        auto ptr = it->buffer.lock();
        if (ptr && std::find(ret.begin(), ret.end(), ptr) == ret.end()) {
            ret.push_back(std::move(ptr));
        }
    }
    return ret;
}

Cursor Editor::fix(Cursor cursor) const {
    auto cur = ::fix(cursor);
    if (_mode->shouldSelectPlusOne()) {
        return cur;
    }

    if (cur.x() == 0) {
        return cur;
    }

    cur.x(std::min(cur.x(), lineAt(cur).size() - 1));
    return cur;
}

Cursor Editor::cursor() const {
    return this->fix(rawCursor());
}

Cursor Editor::moveVertically(Cursor from, long lines) {
    auto &bufferLines = buffer().lines();
    if (bufferLines.empty()) {
        return from;
    }
    const auto last = static_cast<long>(bufferLines.size() - 1);
    const auto y = std::clamp(static_cast<long>(from.y()) + lines, 0l, last);

    if (!_verticalByColumn) {
        // The raw cursor keeps its index, also past the end of short lines.
        from.y(static_cast<size_t>(y));
        return from;
    }

    const auto tabWidth = _bufferView.tabWidth();
    auto column = size_t{};
    if (_wantedColumn && _wantedColumn->first == from.pos()) {
        column = _wantedColumn->second;
    }
    else {
        const auto fitted = fix(from);
        column = columnOf(bufferLines.at(fitted.y()), fitted.x(), tabWidth);
    }

    auto &line = bufferLines.at(static_cast<size_t>(y));
    const auto x = std::min(indexAtColumn(line, column, tabWidth), line.size());
    auto ret = Cursor{buffer(), x, static_cast<size_t>(y)};
    _wantedColumn = {{ret.pos(), column}};
    return ret;
}

Cursor Editor::rawCursor() const {
    // Cursors refer to a mutable buffer even from a const editor.
    return {const_cast<Buffer &>(_bufferView.buffer()), _cursor.pos()};
}

EditorCursor Editor::virtualCursor() {
    return {*this, rawCursor()};
}

Position Editor::screenPositionFromCursor(Position editorPos) const {
    return _bufferView.screenPositionFromCursor(editorPos);
}

Cursor Editor::cursorFromScreenPosition(Position screenPos) const {
    return _bufferView.cursorFromScreenPosition(screenPos);
}

Cursor Editor::cursor(Cursor c, bool deselect) {
    auto position = c.pos();
    const auto &lines = buffer().lines();
    if (position.y() > lines.size()) {
        position.y(lines.size());
    }
    if (_cursor.buffer() != &buffer()) {
        _cursor = TrackedPosition{buffer(), position};
    }
    else {
        _cursor.pos(position);
    }
    fitCursor();
    if (deselect) {
        _selectionAnchor.reset();
    }

    if (auto w = window()) {
        w->triggerRedraw();
    }

    return rawCursor();
}

Cursor Editor::cursor(Position position) {
    return cursor({buffer(), position});
}

void Editor::selectionAnchor(Cursor cursor) {
    _selectionAnchor.emplace(buffer(), cursor.pos());
}

std::optional<Cursor> Editor::selectionAnchor() const {
    if (!_selectionAnchor) {
        return std::nullopt;
    }
    return Cursor{const_cast<Buffer &>(_bufferView.buffer()),
                  _selectionAnchor->pos()};
}

void Editor::clearSelection() {
    _selectionAnchor = {};
}

CursorRange Editor::selection() {
    if (_mode->isBlockSelection()) {
        if (!_selectionAnchor) {
            return {home(cursor()), end(cursor())};
        }

        auto range = CursorRange{*selectionAnchor(), cursor()};
        range.beginPosition(home(range.begin()));
        range.endPosition(right(end(range.end())));
        return range;
    }

    if (_selectionAnchor) {
        auto range = CursorRange{*selectionAnchor(), rawCursor()};
        if (_mode->isSelectionInclusive()) {
            range.endPosition(right(range.end(), false));
        }
        return range;
    }
    return {rawCursor()};
}

bool Editor::isBlockSelection() const {
    return _mode->isBlockSelection();
}

void Editor::selection(CursorRange range) {
    selectionAnchor(range.begin());
    cursor(range.end());
}

void Editor::mode(std::shared_ptr<IMode> mode, bool endsUndoStep) {
    // This seems silly, but it is required when for example switching from
    // normal mode so that the virtual cursor position matches up with the
    // actual cursor position
    cursor(cursor());

    if (_mode) {
        _mode->exit(*this);
    }
    _mode = std::move(mode);
    if (endsUndoStep) {
        buffer().history().markMajor();
    }
    _mode->start(*this);
}

IMode &Editor::mode() {
    return *_mode;
}

void Editor::showScrollbar(bool value) {
    _bufferView.showScrollbar(value);
}

void Editor::showLines(bool value) {
    _bufferView.showLines(value);
}

bool Editor::keyPress(std::shared_ptr<IEnvironment> env) {
    if (_mode) {
        if (_mode->keyPress(env)) {
            if (_mode->isEverythingMajor()) {
                _bufferView.buffer().history().markMajor();
            }
            return true;
        }
        else {
            return false;
        }
    }

    return false;
}

bool Editor::mouseDown(int x, int y) {
    if (!isInside(x, y)) {
        return false;
    }
    if (static_cast<size_t>(y) < _bufferView.y()) {
        return true; // The title row.
    }

    // A click on the scroll indicator scrolls there; the cursor stays.
    if (_bufferView.isScrollbar(static_cast<size_t>(x))) {
        _bufferView.scrollToScrollbarRow(static_cast<size_t>(y));
        return true;
    }

    //    int relX = x - this->x() - _bufferView.numberWidth();
    //    int relY = y - this->y();

    // TODO: It does not seem to select when clicking where there is no text
    //    cursor(::fix(Cursor(buffer(), relX, relY + _bufferView.yScroll())));
    cursor(::fix(_bufferView.cursorFromScreenPosition(
        Position{static_cast<size_t>(x), static_cast<size_t>(y)})));

    return true;
}

void Editor::updateCursor(IScreen &screen) const {
    // Make the cursor appear as it is on the line but can stay on same x
    // position between longer lines
    auto position = _bufferView.cursorToScreen(cursor().pos());

    screen.cursor(position.x(), position.y());
}

void Editor::draw(IScreen &screen) {
    // The cursor follows edits made elsewhere (a reload from disk, another
    // editor on the same buffer). Scroll to it if it moved that way; a view
    // scrolled by the user with the cursor in place is left as it is.
    if (_cursor.pos() != _fittedCursor) {
        fitCursor();
    }

    fillRect(screen, {' ', Palette::standard}, x(), y(), width(), height());

    placeBufferView(); // The buffer, and so its name, may have changed.
    if (auto header = headerText(); !header.empty() && height() > 1) {
        auto row = FString{};
        if (!_headerButton.empty()) {
            row += FString{_headerButton, Palette::identifier};
        }
        row += FString{" " + header + " ", Palette::lineNumbers};
        fillRect(screen, {' ', Palette::lineNumbers}, x(), y(), width(), 1);
        screen.draw(x(), y(), visibleColumns(row, 0, width(), 4));
    }

    _bufferView.draw(screen);
    drawOtherCursors(screen);

    if (auto sel = selection(); !sel.empty()) {
        _bufferView.drawSpecial(screen, sel, Palette::selection);
    }
}

void Editor::drawOtherCursors(IScreen &screen) {
    auto &buffer = this->buffer();
    const auto &lines = buffer.lines();
    auto clamp = [&](Position p) {
        if (lines.empty()) {
            return Position{0, 0};
        }
        const auto y = std::min(p.y(), lines.size() - 1);
        return Position{std::min(p.x(), lines.at(y).size()), y};
    };
    for (auto &other : _others) {
        const auto colour = static_cast<FormatType>(other.colour);
        const auto cursor = clamp(other.cursor);
        if (other.anchor) {
            auto a = clamp(*other.anchor);
            auto b = cursor;
            if (std::pair{b.y(), b.x()} < std::pair{a.y(), a.x()}) {
                std::swap(a, b);
            }
            if (a != b) {
                _bufferView.drawSpecial(screen,
                                        CursorRange{buffer, a, b},
                                        Palette::userSelection + colour);
            }
        }
        const auto &view = _bufferView;
        auto visible = [&](Position at, size_t cells) {
            return at.y() >= view.y() && at.y() < view.y() + view.height() &&
                   at.x() >= view.x() &&
                   at.x() + cells <= view.x() + view.width();
        };
        if (cursor.x() < lines.at(cursor.y()).size()) {
            _bufferView.drawSpecial(
                screen,
                CursorRange{buffer, cursor, {cursor.x() + 1, cursor.y()}},
                Palette::userCursor + colour);
        }
        else if (auto at = _bufferView.cursorToScreen(cursor); visible(at, 1)) {
            // After the line's last character (an empty line): no character
            // to colour, so a cell of its own
            screen.draw(
                at.x(), at.y(), FString{" ", Palette::userCursor + colour});
        }

        // Their name after the end of the line, where there is room
        if (other.name.empty() || lines.empty()) {
            continue;
        }
        const auto end = _bufferView.cursorToScreen(
            {lines.at(cursor.y()).size(), cursor.y()});
        const auto label =
            FString{" ◂ " + other.name + " ", Palette::userCursor + colour};
        if (end.y() >= view.y() && end.y() < view.y() + view.height() &&
            end.x() + 2 + label.size() < view.x() + view.width()) {
            screen.draw(end.x() + 2, end.y(), label);
        }
    }
}

void Editor::height(size_t value) {
    View::height(value);
    placeBufferView();
}

void Editor::width(size_t value) {
    View::width(value);
    _bufferView.width(value);
}

size_t Editor::width() const {
    return View::width();
}

size_t Editor::height() const {
    return View::height();
}

void Editor::x(size_t x) {
    View::x(x);
    _bufferView.x(x);
}

void Editor::y(size_t y) {
    View::y(y);
    placeBufferView();
}

void Editor::showHeader(bool value, std::filesystem::path root) {
    _showHeader = value;
    _headerRoot = std::move(root);
    placeBufferView();
}

std::string Editor::headerText() {
    if (!_showHeader) {
        return {};
    }
    auto *file = buffer().file();
    if (!file) {
        return {}; // Unnamed: no title row.
    }
    auto name = std::string{};
    if (auto *unsavable = dynamic_cast<UnsavableFile *>(file)) {
        name = unsavable->title();
    }
    else if (auto *memory = dynamic_cast<MemoryFile *>(file)) {
        return memory->title(); // Never unsaved: it is all in memory
    }
    else {
        auto path = file->path();
        if (!_headerRoot.empty()) {
            if (auto relative = path.lexically_relative(_headerRoot);
                !relative.empty() && *relative.begin() != "..") {
                path = relative;
            }
        }
        name = path.string();
    }
    if (buffer().isChanged()) {
        name += " *";
    }
    if (file->isReadOnly()) {
        name += "  (read-only)";
    }
    return name;
}

void Editor::placeBufferView() {
    const auto rows = !headerText().empty() && View::height() > 1 ? 1 : 0;
    // Only on a change: a resize rewraps the lines.
    if (_bufferView.y() != View::y() + rows) {
        _bufferView.y(View::y() + rows);
    }
    if (_bufferView.height() != View::height() - rows) {
        _bufferView.height(View::height() - rows);
    }
}

size_t Editor::x() const {
    return View::x();
}

size_t Editor::y() const {
    return View::y();
}

void Editor::scrollLines(int lines) {
    _bufferView.scrollLines(lines);
    if (_bufferView.height() == 0) {
        return;
    }
    const auto top = _bufferView.cursorFromScreenPosition(
        {_bufferView.x(), _bufferView.y()});
    const auto bottom = _bufferView.cursorFromScreenPosition(
        {_bufferView.x(), _bufferView.y() + _bufferView.height() - 1});
    auto position = cursor().pos();
    if (position.y() < top.y()) {
        position = {position.x(), top.y()};
    }
    else if (position.y() > bottom.y()) {
        position = {position.x(), bottom.y()};
    }
    if (position != cursor().pos()) {
        // Setting the cursor scrolls to it, with a margin: keep the scroll.
        const auto scrolled = _bufferView.yScroll();
        cursor(fix(Cursor{buffer(), position}));
        _bufferView.yScroll(scrolled);
    }
    // Not scrolled back to the cursor when drawn.
    _fittedCursor = _cursor.pos();
}

void Editor::fitCursor() {
    _fittedCursor = _cursor.pos();
    _bufferView.fitPosition(_bufferView.cursorToLocal(cursor().pos()));
    if (_bufferView.shouldWrap()) {
        _bufferView.xScroll(0);
    }
}

bool Editor::closeBuffer() {
    for (; !_openedBuffers.empty();) {
        auto buffer = _openedBuffers.back().buffer.lock();
        if (!buffer) {
            _openedBuffers.pop_back();
            continue;
        }
        if (buffer) {
            restoreState(std::move(_openedBuffers.back()));
            _openedBuffers.pop_back();
            return true;
        }
    }

    return false;
}

void Editor::removeEmptyUnsavedBufferHistory() {
    if (_openedBuffers.empty()) {
        return;
    }

    auto buffer = _openedBuffers.front().buffer.lock();

    /// If it is only a empty unsaved buffer at startup. Nobody will miss it.
    /// Gone already if opening the file closed it (see MainWindow::open).
    if (!buffer || (buffer->empty() && !buffer->file())) {
        _openedBuffers.erase(_openedBuffers.begin());
    }
}

void Editor::restoreState(SavedState state) {
    _selectionAnchor.reset();
    _bufferView.buffer(state.buffer.lock());
    auto scroll = state.scroll;
    _bufferView.scroll(scroll.x(), scroll.y());
    cursor({buffer(), state.pos});
    fitCursor();
}
