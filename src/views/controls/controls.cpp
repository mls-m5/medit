#include "views/controls/controls.h"
#include "modes/insertmode.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/displaycolumns.h"
#include "views/editor.h"
#include <algorithm>
#include <charconv>

using namespace controlkeys;

namespace {

/// `text` in `format`, cut to `width` columns.
FString fitted(std::string_view text, FormatType format, size_t width) {
    return visibleColumns(FString{text, format}, 0, width);
}

} // namespace

// Control ---------------------------------------------------------------

void Control::updateCursor(IScreen &screen) const {
    screen.cursor(x(), y());
}

FormatType Control::style() const {
    return focused() ? Palette::selection : Palette::standard;
}

// CheckBox --------------------------------------------------------------

void CheckBox::draw(IScreen &screen) {
    screen.draw(
        x(), y(), fitted(_value ? "[x] on" : "[ ] off", style(), width()));
}

bool CheckBox::keyPress(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    if (isEnter(key) || isSpace(key) || isLeft(key) || isRight(key)) {
        _value = !_value;
        changed();
        return true;
    }
    return false;
}

bool CheckBox::mouseDown(int, int) {
    _value = !_value;
    changed();
    return true;
}

// Choice ----------------------------------------------------------------

Choice::Choice(std::vector<std::string> options, size_t index)
    : _options{std::move(options)}
    , _index{_options.empty() ? 0 : std::min(index, _options.size() - 1)} {}

const std::string &Choice::value() const {
    static const auto none = std::string{};
    return _options.empty() ? none : _options.at(_index);
}

bool Choice::value(const std::string &value) {
    auto it = std::find(_options.begin(), _options.end(), value);
    if (it == _options.end()) {
        return false;
    }
    _index = static_cast<size_t>(it - _options.begin());
    return true;
}

void Choice::draw(IScreen &screen) {
    auto text = focused() ? "< " + value() + " >" : "  " + value();
    screen.draw(x(), y(), fitted(text, style(), width()));
}

void Choice::step(int direction) {
    if (_options.size() < 2) {
        return;
    }
    const auto n = _options.size();
    _index = direction < 0 ? (_index + n - 1) % n : (_index + 1) % n;
    changed();
}

bool Choice::keyPress(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    if (isLeft(key)) {
        step(-1);
        return true;
    }
    if (isRight(key) || isSpace(key) || isEnter(key)) {
        step(1);
        return true;
    }
    return false;
}

bool Choice::mouseDown(int, int) {
    step(1);
    return true;
}

// TextField -------------------------------------------------------------

TextField::TextField(std::string value)
    : _value{std::move(value)}
    , _placeholder{"(none)"} {}

TextField::~TextField() = default;

void TextField::change(std::string value) {
    if (value == _value) {
        return;
    }
    _value = std::move(value);
    changed();
}

void TextField::placeEditor() {
    _editor->x(x());
    _editor->y(y());
    _editor->width(width());
    _editor->height(1);
}

void TextField::startEditing() {
    _editor = std::make_unique<Editor>(this, std::make_shared<Buffer>(true));
    _editor->showLines(false);
    _editor->buffer().text(_value);
    // Insert mode first: the cursor may then be after the last character.
    _editor->mode(createInsertMode());
    _editor->cursor(_editor->buffer().end());
    placeEditor();
}

void TextField::draw(IScreen &screen) {
    if (_editor) {
        placeEditor();
        _editor->draw(screen);
        return;
    }
    if (_value.empty()) {
        screen.draw(x(),
                    y(),
                    visibleColumns(
                        FString{_placeholder, Palette::comment}, 0, width()));
        return;
    }
    screen.draw(x(), y(), fitted(_value, style(), width()));
}

bool TextField::keyPressNotEditing(std::shared_ptr<IEnvironment> env) {
    if (isEnter(env->key())) {
        startEditing();
        return true;
    }
    return false;
}

bool TextField::keyPress(std::shared_ptr<IEnvironment> env) {
    if (!_editor) {
        _error.clear();
        return keyPressNotEditing(env);
    }
    const auto key = env->key();
    if (key == KeyEvent{Key::Escape}) {
        _editor.reset();
        _error.clear();
        return true;
    }
    if (isEnter(key)) {
        auto text = _editor->buffer().text();
        // A single line, without the newline the buffer may end with.
        if (auto newline = text.find('\n'); newline != std::string::npos) {
            text.erase(newline);
        }
        if (_validator) {
            _error = _validator(text);
            if (!_error.empty()) {
                return true; // Still editing.
            }
        }
        _editor.reset();
        change(std::move(text));
        return true;
    }
    // Only the shortcuts for editing text: the others (save, open, the
    // palette, ...) would work on this field's editor.
    const auto isWordMove = (key.key == Key::Left || key.key == Key::Right) &&
                            key.modifiers == Modifiers::Ctrl;
    const auto isShortcut =
        key.modifiers != Modifiers::None && key.key != Key::Text && !isWordMove;
    const auto isTextShortcut =
        key.key == Key::KeyCombination && key.modifiers == Modifiers::Ctrl &&
        std::string_view{"CXZY\b"}.find(key.symbol.front()) !=
            std::string_view::npos;
    if (!isShortcut || isTextShortcut) {
        _editor->keyPress(env);
    }
    return true; // An editing field takes every key.
}

void TextField::updateCursor(IScreen &screen) const {
    if (_editor) {
        _editor->updateCursor(screen);
        return;
    }
    Control::updateCursor(screen);
}

// Confirmation ----------------------------------------------------------

Confirmation::Confirmation(FString message, std::string yes)
    : View{nullptr}
    , _yes{std::move(yes)} {
    auto start = message.begin();
    for (auto it = message.begin(); it != message.end(); ++it) {
        if (it->c == '\n') {
            _lines.emplace_back(start, it);
            start = it + 1;
        }
    }
    _lines.emplace_back(start, message.end());
}

void Confirmation::draw(IScreen &screen) {
    for (size_t i = 0; i < _lines.size() && i < height(); ++i) {
        screen.draw(
            x() + 1,
            y() + i,
            visibleColumns(_lines.at(i), 0, width() > 1 ? width() - 1 : 0));
    }
    if (_lines.size() + 1 < height()) {
        auto keys = FString{"y " + _yes + "   n cancel", Palette::comment};
        screen.draw(x() + 1,
                    y() + _lines.size() + 1,
                    visibleColumns(keys, 0, width() > 1 ? width() - 1 : 0));
    }
}

void Confirmation::answer(bool yes) {
    if (auto f = std::exchange(_answer, nullptr)) {
        f(yes);
    }
}

bool Confirmation::keyPress(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    if (isText(key, 'y')) {
        answer(true);
        return true;
    }
    if (isText(key, 'n')) {
        answer(false);
        return true;
    }
    return key != KeyEvent{Key::Escape}; // Other keys do nothing.
}

void Confirmation::updateCursor(IScreen &screen) const {
    screen.cursor(x() + 1, y() + _lines.size() + 1);
}

// NumberField -----------------------------------------------------------

NumberField::NumberField(size_t value, size_t min, size_t max)
    : TextField{std::to_string(std::clamp(value, min, max))}
    , _min{min}
    , _max{max} {
    placeholder(FString{std::to_string(_min)});
    validator([this](const std::string &text) -> std::string {
        auto value = size_t{};
        auto [end, error] =
            std::from_chars(text.data(), text.data() + text.size(), value);
        if (text.empty() || error != std::errc{} ||
            end != text.data() + text.size() || value < _min || value > _max) {
            return "A number from " + std::to_string(_min) + " to " +
                   std::to_string(_max);
        }
        return {};
    });
}

size_t NumberField::number() const {
    auto value = _min;
    const auto &text = this->value();
    std::from_chars(text.data(), text.data() + text.size(), value);
    return std::clamp(value, _min, _max);
}

void NumberField::number(size_t value) {
    this->value(std::to_string(std::clamp(value, _min, _max)));
}

bool NumberField::keyPressNotEditing(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    const auto current = number();
    if (isLeft(key)) {
        if (current > _min) {
            change(std::to_string(current - 1));
        }
        return true;
    }
    if (isRight(key)) {
        if (current < _max) {
            change(std::to_string(current + 1));
        }
        return true;
    }
    return TextField::keyPressNotEditing(env);
}
