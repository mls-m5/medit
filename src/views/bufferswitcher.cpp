#include "views/bufferswitcher.h"
#include "keys/event.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/displaycolumns.h"

BufferSwitcher::BufferSwitcher(std::vector<std::shared_ptr<Buffer>> buffers,
                               std::vector<FString> names)
    : View{nullptr}
    , _buffers{std::move(buffers)}
    , _names{std::move(names)} {}

void BufferSwitcher::move(int step) {
    if (_buffers.empty()) {
        return;
    }
    const auto size = static_cast<int>(_buffers.size());
    _current = static_cast<size_t>(
        ((static_cast<int>(_current) + step) % size + size) % size);
}

std::shared_ptr<Buffer> BufferSwitcher::chosen() const {
    return _current < _buffers.size() ? _buffers.at(_current) : nullptr;
}

int BufferSwitcher::step(const KeyEvent &key) {
    const auto ctrl = Modifiers::Ctrl;
    const auto ctrlShift = static_cast<Modifiers>(
        static_cast<int>(Modifiers::Ctrl) | static_cast<int>(Modifiers::Shift));
    if (key == KeyEvent{Key::KeyCombination, '\t', ctrl} ||
        key == KeyEvent{Key::PageDown, {}, ctrl}) {
        return 1;
    }
    if (key == KeyEvent{Key::KeyCombination, '\t', ctrlShift} ||
        key == KeyEvent{Key::PageUp, {}, ctrl}) {
        return -1;
    }
    return 0;
}

void BufferSwitcher::draw(IScreen &screen) {
    for (size_t row = 0; row < height(); ++row) {
        const auto format =
            row == _current ? Palette::currentLine : Palette::standard;
        auto line = FString{width(), FChar{' ', format}};
        screen.draw(x(), y() + row, line);
        if (row >= _names.size()) {
            continue;
        }
        auto name = FString{" "} + _names.at(row);
        if (row == _current) {
            for (auto &c : name) {
                if (c.f == Palette::standard) {
                    c.f = Palette::currentLine;
                }
            }
        }
        screen.draw(x(), y() + row, visibleColumns(name, 0, width()));
    }
}

bool BufferSwitcher::keyPress(std::shared_ptr<IEnvironment> env) {
    const auto key = env->key();
    if (auto s = step(key)) {
        move(s);
    }
    else if (key == KeyEvent{Key::Down}) {
        move(1);
    }
    else if (key == KeyEvent{Key::Up}) {
        move(-1);
    }
    else if (key.key == Key::Text && key.symbol == '\n') {
        if (_choose) {
            _choose(chosen());
        }
        return true;
    }
    else {
        return false; // Escape closes the popup: nothing is switched.
    }
    if (_activity) {
        _activity();
    }
    return true;
}

void BufferSwitcher::updateCursor(IScreen &screen) const {
    screen.cursor(x(), y() + _current);
}
