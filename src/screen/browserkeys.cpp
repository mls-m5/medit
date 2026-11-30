#include "screen/browserkeys.h"
#include <array>
#include <cctype>
#include <string>
#include <utility>

namespace {

constexpr auto namedKeys = std::array<std::pair<std::string_view, Key>, 22>{{
    {"ArrowUp", Key::Up},     {"ArrowDown", Key::Down},
    {"ArrowLeft", Key::Left}, {"ArrowRight", Key::Right},
    {"Home", Key::Home},      {"End", Key::End},
    {"PageUp", Key::PageUp},  {"PageDown", Key::PageDown},
    {"Delete", Key::Delete},  {"Escape", Key::Escape},
    {"F1", Key::F1},          {"F2", Key::F2},
    {"F3", Key::F3},          {"F4", Key::F4},
    {"F5", Key::F5},          {"F6", Key::F6},
    {"F7", Key::F7},          {"F8", Key::F8},
    {"F9", Key::F9},          {"F10", Key::F10},
    {"F11", Key::F11},        {"F12", Key::F12},
}};

Modifiers modifiers(bool ctrl, bool alt, bool shift = false) {
    return static_cast<Modifiers>(
        (ctrl ? static_cast<int>(Modifiers::Ctrl) : 0) |
        (alt ? static_cast<int>(Modifiers::Alt) : 0) |
        (shift ? static_cast<int>(Modifiers::Shift) : 0));
}

/// One UTF-8 character.
bool isOneCharacter(std::string_view key) {
    if (key.empty()) {
        return false;
    }
    const auto first = static_cast<unsigned char>(key.front());
    const auto size = first < 0x80   ? 1u
                      : first < 0xE0 ? 2u
                      : first < 0xF0 ? 3u
                                     : 4u;
    return key.size() == size;
}

} // namespace

std::optional<KeyEvent> browserKey(std::string_view key,
                                   bool ctrl,
                                   bool alt,
                                   bool shift) {
    const auto mods = modifiers(ctrl, alt);
    if (key == "Enter") {
        if (ctrl || alt) {
            return KeyEvent{Key::KeyCombination, '\n', mods};
        }
        return KeyEvent{Key::Text, '\n'};
    }
    if (key == "Tab") {
        if (ctrl || alt || shift) {
            return KeyEvent{
                Key::KeyCombination, '\t', modifiers(ctrl, alt, shift)};
        }
        return KeyEvent{Key::Tab, '\t'};
    }
    if (key == "Backspace") {
        if (ctrl || alt) {
            return KeyEvent{Key::KeyCombination, '\b', mods};
        }
        return KeyEvent{Key::Backspace};
    }
    for (auto [name, value] : namedKeys) {
        if (key == name) {
            if (value == Key::F8 && shift) {
                return KeyEvent{value, {}, modifiers(ctrl, alt, true)};
            }
            return KeyEvent{value, {}, mods};
        }
    }
    if (!isOneCharacter(key)) {
        return std::nullopt; // Shift, Dead, Process (IME)...: no key here
    }
    // AltGr is Ctrl+Alt in browsers: a character to type.
    if ((ctrl && alt) || (!ctrl && !alt)) {
        return std::nullopt;
    }
    auto symbol = std::string{key};
    if (symbol.size() == 1) {
        symbol[0] = static_cast<char>(
            std::toupper(static_cast<unsigned char>(symbol[0])));
    }
    return KeyEvent{Key::KeyCombination, Utf8Char{symbol}, mods};
}
