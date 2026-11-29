#include "views/findbar.h"
#include "keys/event.h"
#include "modes/insertmode.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorops.h"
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
        _field->cursor(_field->buffer().end());
    }
}

FindBar::~FindBar() = default;

std::string FindBar::query() const {
    return _field->buffer().text();
}

size_t FindBar::rightColumns() const {
    return 3 * 4 + 1 + textColumns(_status);
}

void FindBar::place() {
    const auto right = std::min(rightColumns(), width());
    _field->x(x());
    _field->y(y());
    _field->width(width() - right);
    _field->height(height() ? 1 : 0);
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
    auto right = toggle("Aa", _options.matchCase) +
                 toggle("ab", _options.wholeWord) +
                 toggle(".*", _options.regex) + FString{" "} + _status;
    const auto columns = std::min(textColumns(right), width());
    screen.draw(
        x() + width() - columns, y(), visibleColumns(right, 0, columns));
}

bool FindBar::keyPress(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    if ((key.key == Key::Text && key.symbol == '\n') ||
        key == KeyEvent{Key::Down}) {
        if (_step) {
            _step(1);
        }
        return true;
    }
    if (key == KeyEvent{Key::Up}) {
        if (_step) {
            _step(-1);
        }
        return true;
    }
    if (key.key == Key::KeyCombination && key.modifiers == Modifiers::Alt) {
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
    const auto before = query();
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
    _field->updateCursor(screen);
}

bool FindBar::mouseDown(int x, int) {
    // The toggles, from the right edge of the field.
    const auto start = static_cast<int>(_field->x() + _field->width());
    if (x < start) {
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
    return _field.get();
}
