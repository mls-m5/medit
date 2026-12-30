#pragma once

#include "meditfwd.h"
#include "text/utf8char.h"
#include <functional>
#include <string>
#include <variant>

enum class Key {
    Unknown,
    Any,
    Text,
    KeyCombination,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    PageUp,
    PageDown,
    Backspace,
    Delete,
    Space,
    Escape,
    Cancel,
    Tab,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    Quit,
};

enum class Modifiers {
    None = 0,
    Ctrl = 1 << 0,
    Alt = 1 << 1,
    /// Only for Ctrl+Shift+Tab, Shift+Tab and Shift+F8: text keys come
    /// shifted already.
    Shift = 1 << 2,
};

class KeyEvent {
public:
    constexpr KeyEvent() = default;
    constexpr KeyEvent(const KeyEvent &) = default;
    constexpr KeyEvent(KeyEvent &&) = default;
    constexpr KeyEvent &operator=(const KeyEvent &) = default;
    constexpr KeyEvent &operator=(KeyEvent &&) = default;
    ~KeyEvent() = default;

    constexpr KeyEvent(Key key,
                       Utf8Char symbol = {},
                       Modifiers modifiers = Modifiers::None,
                       bool state = true)
        : key(key)
        , symbol(symbol)
        , modifiers(modifiers)
        , state(state) {}

    constexpr friend bool operator==(const KeyEvent &a, const KeyEvent &b) {
        return a.key == b.key && a.modifiers == b.modifiers &&
               a.state == b.state && a.symbol == b.symbol;
    }

    constexpr friend bool operator!=(const KeyEvent &a, const KeyEvent &b) {
        return !(a == b);
    }

    bool hasModifiers() const {
        return modifiers != Modifiers::None;
    }

    /// Create a key event from string representation
    static KeyEvent translate(std::string name);

    /// How a shortcut is shown to the user, e.g. "Ctrl+O" or "F4". Empty for
    /// events that are not shortcuts.
    std::string description() const;

    Key key = Key::Unknown;
    Utf8Char symbol = {};
    Modifiers modifiers = Modifiers::None;
    bool state = true;

    void visit(Archive &arch);
};

struct MouseDownEvent {
public:
    int button = 1;
    int x = -1;
    int y = -1;

    void visit(Archive &arch);
};

/// The mouse moved with `button` held (a drag).
struct MouseMoveEvent {
public:
    int button = 1;
    int x = -1;
    int y = -1;

    void visit(Archive &arch);
};

struct MouseUpEvent {
public:
    int button = 1;
    int x = -1;
    int y = -1;

    void visit(Archive &arch);
};

/// The mouse wheel at (x, y): `steps` up (positive) or down (negative);
/// the window decides how far a step goes ("wheel_lines").
struct MouseWheelEvent {
public:
    int x = -1;
    int y = -1;
    int steps = 0;
    /// Exact lines instead (a finger's drag, which the text follows); 0:
    /// `steps` of the setting wheel_lines. Optional: an older peer reads
    /// steps alone.
    int lines = 0;

    void visit(Archive &arch);
};

struct NullEvent {
    void visit(Archive &arch);
};

struct PasteEvent {
    std::string text;

    void visit(Archive &arch);
};

struct ResizeEvent {
    size_t width;
    size_t height;

    void visit(Archive &arch);
};

using Event = std::variant<NullEvent,
                           KeyEvent,
                           MouseDownEvent,
                           MouseMoveEvent,
                           PasteEvent,
                           ResizeEvent,
                           MouseUpEvent,
                           MouseWheelEvent>; // New ones last: serialized
                                             // by index

/// Serialization
void load(Archive &arch, Event &e);
void save(Archive &arch, Event &e);
