#include "views/controls/form.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/displaycolumns.h"
#include <algorithm>

using namespace controlkeys;

namespace {

/// Columns before the label: a mark and a space.
constexpr size_t markColumns = 2;
/// Columns between the label and the control, and the control and the note.
constexpr size_t gap = 2;
/// The value's columns when there is room.
constexpr size_t valueColumns = 22;

/// `text` with every character in `format`.
FString formatted(FString text, FormatType format) {
    for (auto &c : text) {
        c.f = format;
    }
    return text;
}

} // namespace

Form::Form()
    : View{nullptr}
    , _help{"↑↓ move  ←→ change  Enter edit  Esc close", Palette::comment} {}

Form::~Form() = default;

void Form::section(FString title) {
    _rows.push_back({std::move(title), nullptr, {}, {}, {}});
}

size_t Form::add(FString label,
                 std::shared_ptr<Control> control,
                 FString description) {
    _rows.push_back(
        {std::move(label), std::move(control), std::move(description), {}, {}});
    const auto index = _rows.size() - 1;
    if (!currentControl()) {
        select(index);
    }
    return index;
}

void Form::note(size_t row, FString text) {
    _rows.at(row).note = std::move(text);
}

void Form::description(size_t row, FString text) {
    _rows.at(row).description = std::move(text);
}

void Form::mark(size_t row, FString text) {
    _rows.at(row).mark = std::move(text);
}

void Form::current(size_t row) {
    if (row < _rows.size() && _rows.at(row).control) {
        select(row);
    }
}

Control *Form::currentControl() const {
    if (_current >= _rows.size()) {
        return nullptr;
    }
    return _rows.at(_current).control.get();
}

void Form::select(size_t row) {
    if (auto control = currentControl()) {
        control->focused(false);
    }
    _current = row;
    if (auto control = currentControl()) {
        control->focused(true);
    }
    scrollToCurrent();
}

void Form::move(int direction) {
    auto row = _current;
    while (true) {
        if (direction < 0 ? row == 0 : row + 1 >= _rows.size()) {
            return; // No row with a control that way.
        }
        row = direction < 0 ? row - 1 : row + 1;
        if (_rows.at(row).control) {
            select(row);
            return;
        }
    }
}

size_t Form::listHeight() const {
    // The separator, the description and the keys, if there is room.
    return height() > 4 ? height() - 3 : height();
}

void Form::scrollToCurrent() {
    const auto rows = std::max<size_t>(listHeight(), 1);
    if (_current < _top) {
        _top = _current;
    }
    if (_current >= _top + rows) {
        _top = _current - rows + 1;
    }
    // Show the section title above the first row of a section.
    if (_top > 0 && _top == _current && !_rows.at(_top - 1).control) {
        --_top;
    }
}

size_t Form::labelColumns() const {
    auto columns = size_t{0};
    for (const auto &row : _rows) {
        if (row.control) {
            columns = std::max(columns, textColumns(row.label));
        }
    }
    // Leave the value room on narrow screens.
    const auto limit = width() > 2 * valueColumns ? width() / 2 : width() / 3;
    return std::min(columns, limit);
}

void Form::placeControls() {
    const auto labelEnd = x() + markColumns + labelColumns() + gap;
    const auto available =
        x() + width() > labelEnd ? x() + width() - labelEnd : 0;
    const auto rows = listHeight();
    for (size_t i = 0; i < _rows.size(); ++i) {
        auto &control = _rows.at(i).control;
        if (!control) {
            continue;
        }
        const auto shown = i >= _top && i < _top + rows;
        control->x(labelEnd);
        // Rows scrolled out of view are placed below the form, where
        // clicks do not find them.
        control->y(shown ? y() + (i - _top) : y() + height());
        control->width(std::min(valueColumns, available));
        control->height(1);
    }
}

void Form::draw(IScreen &screen) {
    if (width() == 0 || height() == 0) {
        return;
    }
    scrollToCurrent();
    placeControls();

    const auto rows = listHeight();
    const auto labels = labelColumns();
    for (size_t line = 0; line < rows; ++line) {
        const auto index = _top + line;
        const auto rowY = y() + line;
        if (index >= _rows.size()) {
            continue;
        }
        const auto &row = _rows.at(index);
        if (!row.control) {
            auto title =
                FString{" "} + formatted(row.label, Palette::statement);
            screen.draw(x(), rowY, visibleColumns(title, 0, width()));
            continue;
        }
        const auto selected = index == _current;
        const auto format = selected ? Palette::selection : Palette::standard;
        if (selected) {
            screen.draw(x(), rowY, FString{width(), FChar{' ', format}});
        }
        auto text = formatted(row.mark, format);
        text.resize(markColumns, FChar{' ', format});
        text += visibleColumns(formatted(row.label, format), 0, labels);
        screen.draw(x(), rowY, visibleColumns(text, 0, width()));

        row.control->draw(screen);

        const auto noteX = row.control->x() + row.control->width() + gap;
        if (!row.note.empty() && noteX < x() + width()) {
            screen.draw(
                noteX,
                rowY,
                visibleColumns(
                    formatted(row.note, selected ? format : Palette::comment),
                    0,
                    x() + width() - noteX));
        }
    }

    if (rows == height()) {
        return; // No room for the bottom lines.
    }
    auto line = std::string{};
    for (size_t i = 0; i < width(); ++i) {
        line += "─";
    }
    screen.draw(x(), y() + rows, FString{line, Palette::lineNumbers});

    auto description = FString{};
    if (auto control = currentControl()) {
        auto message = control->message();
        description = message.empty()
                          ? _rows.at(_current).description
                          : formatted(std::move(message), Palette::error);
    }
    screen.draw(x(),
                y() + rows + 1,
                visibleColumns(FString{" "} + description, 0, width()));
    screen.draw(
        x(), y() + rows + 2, visibleColumns(FString{" "} + _help, 0, width()));
}

bool Form::keyPress(std::shared_ptr<IEnvironment> env) {
    if (auto control = currentControl(); control && control->keyPress(env)) {
        return true;
    }
    const auto key = env->key();
    if (key.key == Key::Up || isText(key, 'k')) {
        move(-1);
        return true;
    }
    if (key.key == Key::Down || isText(key, 'j')) {
        move(1);
        return true;
    }
    if (key.key == Key::PageUp || key.key == Key::PageDown) {
        for (size_t i = 1; i < std::max<size_t>(listHeight(), 2); ++i) {
            move(key.key == Key::PageUp ? -1 : 1);
        }
        return true;
    }
    if (key.key == Key::Home || key.key == Key::End) {
        for (size_t i = 0; i < _rows.size(); ++i) {
            move(key.key == Key::Home ? -1 : 1);
        }
        return true;
    }
    return false;
}

void Form::updateCursor(IScreen &screen) const {
    if (auto control = currentControl()) {
        control->updateCursor(screen);
        return;
    }
    screen.cursor(x(), y());
}

bool Form::mouseDown(int mouseX, int mouseY) {
    if (mouseY < static_cast<int>(y())) {
        return false;
    }
    const auto line = static_cast<size_t>(mouseY) - y();
    if (line >= listHeight()) {
        return false;
    }
    const auto index = _top + line;
    if (index >= _rows.size() || !_rows.at(index).control) {
        return false;
    }
    if (auto control = currentControl(); control && control->editing()) {
        return true; // Finish editing with Enter or Escape first.
    }
    select(index);
    auto &control = *_rows.at(index).control;
    if (control.isInside(mouseX, mouseY)) {
        control.mouseDown(mouseX, mouseY);
    }
    return true;
}
