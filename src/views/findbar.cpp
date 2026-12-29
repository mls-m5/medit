#include "views/findbar.h"
#include "keys/event.h"
#include "modes/insertmode.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "text/displaycolumns.h"
#include "views/editor.h"
#include <algorithm>

namespace {

/// The toggle as shown: on in the selection's color.
FString toggle(std::string_view label, bool on) {
    return FString{" " + std::string{label} + " ",
                   on ? Palette::selection : Palette::comment};
}

} // namespace

FindBar::FindBar(std::string query, SearchOptions options)
    : View{nullptr}
    , _field{std::make_shared<Editor>(nullptr, std::make_shared<Buffer>(true))}
    , _options{options} {
    _field->mode(createInsertMode());
    _field->showLines(false);
    if (!query.empty()) {
        _field->buffer().text(query);
        // Selected, as after viw: typing replaces it.
        _field->selectionAnchor(_field->buffer().begin());
        _field->cursor(_field->buffer().end());
    }
}

FindBar::~FindBar() = default;

void FindBar::secondField(std::string label, std::string files) {
    _secondLabel = std::move(label);
    _filesField =
        std::make_shared<Editor>(nullptr, std::make_shared<Buffer>(true));
    _filesField->mode(createInsertMode());
    _filesField->showLines(false);
    if (!files.empty()) {
        _filesField->buffer().text(files);
        _filesField->cursor(_filesField->buffer().end());
    }
    place();
}

std::string FindBar::second() const {
    return _filesField ? _filesField->buffer().text() : std::string{};
}

std::string FindBar::query() const {
    return _field->buffer().text();
}

size_t FindBar::rightColumns() const {
    return (_showToggles ? 3 * 4 : 0) + 1 + textColumns(_status);
}

void FindBar::place() {
    // A field given its text before it had a width scrolled to keep the
    // cursor in sight: from the start again, as much as fits.
    auto resize = [](Editor &field, size_t width) {
        if (field.width() != width) {
            field.width(width);
            field.bufferView().xScroll(0);
            field.fitCursor();
        }
    };
    const auto right = std::min(rightColumns(), width());
    _field->x(x());
    _field->y(y());
    resize(*_field, width() - right);
    _field->height(height() ? 1 : 0);
    if (_filesField) {
        const auto label = _secondLabel.size() + 2;
        _filesField->x(x() + label);
        _filesField->y(y() + 1);
        resize(*_filesField, width() > label ? width() - label : 0);
        _filesField->height(height() > 1 ? 1 : 0);
    }
}

void FindBar::onResize(size_t, size_t) {
    place();
}

void FindBar::draw(IScreen &screen) {
    if (width() == 0 || height() == 0) {
        return;
    }
    place(); // The status' width may have changed.
    _field->draw(screen);
    auto right = _showToggles ? toggle("Aa", _options.matchCase) +
                                    toggle("ab", _options.wholeWord) +
                                    toggle(".*", _options.regex)
                              : FString{};
    right += FString{" "} + _status;
    const auto columns = std::min(textColumns(right), width());
    screen.draw(
        x() + width() - columns, y(), visibleColumns(right, 0, columns));
    if (_filesField && height() > 1) {
        screen.draw(
            x(), y() + 1, FString{_secondLabel + "  ", Palette::comment});
        _filesField->draw(screen);
    }
}

bool FindBar::keyPress(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    // Enter on the replacement: replace this match and go to the next.
    if (_replace && _onFiles && key.key == Key::Text && key.symbol == '\n') {
        _replace(false);
        return true;
    }
    if (_enter && key.key == Key::Text && key.symbol == '\n') {
        _enter();
        return true;
    }
    if ((key.key == Key::Text && key.symbol == '\n') ||
        key == KeyEvent{Key::Down}) {
        if (_step) {
            _step(1);
        }
        return true;
    }
    // The history of queries.
    if ((key == KeyEvent{Key::Up, {}, Modifiers::Alt} ||
         key == KeyEvent{Key::Down, {}, Modifiers::Alt}) &&
        !_history.empty()) {
        const auto up = key.key == Key::Up;
        if ((up && _historyIndex == 0) ||
            (!up && _historyIndex >= _history.size())) {
            return true;
        }
        if (_historyIndex == _history.size()) {
            _typed = query();
        }
        _historyIndex = up ? _historyIndex - 1 : _historyIndex + 1;
        const auto text = _historyIndex < _history.size()
                              ? _history.at(_historyIndex)
                              : _typed;
        _field->clearSelection();
        _field->buffer().text(text);
        _field->cursor(_field->buffer().end());
        if (_change) {
            _change();
        }
        return true;
    }
    if (key == KeyEvent{Key::Up}) {
        if (_step) {
            _step(-1);
        }
        return true;
    }
    if (_showToggles && key.key == Key::KeyCombination &&
        key.modifiers == Modifiers::Alt) {
        auto *option = key.symbol == 'C'   ? &_options.matchCase
                       : key.symbol == 'W' ? &_options.wholeWord
                       : key.symbol == 'R' ? &_options.regex
                                           : nullptr;
        if (option) {
            *option = !*option;
            if (_change) {
                _change();
            }
            return true;
        }
    }
    if (key == KeyEvent{Key::Escape}) {
        return false; // The popup closes.
    }
    // Tab and Shift+Tab: the other row (with two rows, next and previous
    // are the same). Never text in a one-line field.
    // (Shift+Tab is a Tab with Shift from the GUI, a key combination from
    // the terminal and the browser.)
    const auto shiftTab =
        key.modifiers == Modifiers::Shift &&
        (key.key == Key::Tab ||
         (key.key == Key::KeyCombination && key.symbol == '\t'));
    if ((key.key == Key::Tab && !key.hasModifiers()) || shiftTab) {
        if (_filesField) {
            _onFiles = !_onFiles;
        }
        return true;
    }
    if (_replace && key.key == Key::KeyCombination &&
        key.modifiers == Modifiers::Alt && key.symbol == 'A') {
        _replace(true);
        return true;
    }
    if (_onFiles && _filesField) {
        _filesField->keyPress(env);
        auto text = second();
        if (text.find('\n') != std::string::npos) {
            text.erase(std::remove(text.begin(), text.end(), '\n'), text.end());
            _filesField->buffer().text(text);
            _filesField->cursor(_filesField->buffer().end());
        }
        return true;
    }
    const auto before = query();
    if (!_field->selection().empty()) {
        // The query given at the start is selected: typed text replaces it,
        // Backspace and Delete remove it, other keys keep it.
        const auto isText =
            key.key == Key::Text ||
            (key.key == Key::KeyCombination &&
             key.modifiers == Modifiers::Ctrl && key.symbol == 'V');
        const auto isErase =
            key.key == Key::Backspace || key.key == Key::Delete;
        if (isText || isErase) {
            _field->cursor(erase(_field->selection()));
        }
        _field->clearSelection();
        if (isErase) {
            if (_change) {
                _change();
            }
            return true;
        }
    }
    _field->keyPress(env);
    // A one-line field: a pasted or typed newline is not part of the query.
    if (auto text = query(); text.find('\n') != std::string::npos) {
        text.erase(std::remove(text.begin(), text.end(), '\n'), text.end());
        _field->buffer().text(text);
        _field->cursor(_field->buffer().end());
    }
    if (query() != before && _change) {
        _change();
    }
    return true;
}

void FindBar::updateCursor(IScreen &screen) const {
    (_onFiles && _filesField ? _filesField : _field)->updateCursor(screen);
}

bool FindBar::mouseDown(int x, int y) {
    // A click in a row's field: typing goes there, the cursor where it was
    // clicked
    if (_filesField && _filesField->isInside(x, y)) {
        _onFiles = true;
        _filesField->mouseDown(x, y);
        return true;
    }
    const auto start = static_cast<int>(_field->x() + _field->width());
    if (_field->isInside(x, y)) {
        _onFiles = false;
        _field->clearSelection();
        _field->mouseDown(x, y);
        return true;
    }
    // The toggles, from the right edge of the field, on its row.
    if (x < start || y != static_cast<int>(_field->y())) {
        return true;
    }
    const auto index = (x - start) / 4;
    auto *option = index == 0   ? &_options.matchCase
                   : index == 1 ? &_options.wholeWord
                   : index == 2 ? &_options.regex
                                : nullptr;
    if (option) {
        *option = !*option;
        if (_change) {
            _change();
        }
    }
    return true;
}

Editor *FindBar::currentEditor() {
    return &active();
}
