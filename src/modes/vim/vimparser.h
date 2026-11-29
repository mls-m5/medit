#pragma once

#include "keys/event.h"
#include <string>
#include <vector>

/// Vim's normal and visual mode grammar (see docs/vim-review.md):
///
///     ["x] [count] command
///     ["x] [count] operator [count] (motion | text object | operator)
///     ["x] [count] motion
///
/// The parser takes one key at a time and says when a command is complete.
/// It knows nothing of buffers; the engine runs what it parsed.
namespace vim {

enum class ParseMode {
    Normal,
    Visual, ///< An operator acts on the selection; i/a start a text object
};

/// A complete command, as typed.
struct Parsed {
    /// The register ("x), or 0 for the unnamed one.
    char32_t reg = 0;
    /// The counts multiplied ("2d3w" is 6), 0 if none was typed.
    int count = 0;
    /// The operator ("d", "c", "y", ">", "<", "=", "g~", "gu", "gU"), or
    /// empty.
    std::string op;
    /// The operator repeated ("dd", ">>", "gUU", "gUgU"): it acts on lines.
    bool doubled = false;
    /// The motion ("w", "j", "gg", "f", ...) or text object ("iw", "a("),
    /// for an operator or alone; empty for a command.
    std::string motion;
    bool isObject = false;
    /// A command that is not an operator or a motion ("x", "p", "i", "o",
    /// "u", ".", "r", "v", ...), or empty.
    std::string command;
    /// The character after f, t, F, T, r, m, ', ` and the like.
    char32_t argument = 0;
    /// What was typed, for repeating it with . and for showing it.
    std::vector<KeyEvent> keys;

    bool operator==(const Parsed &) const = default;
};

/// `c` as UTF-8.
std::string toUtf8(char32_t c);

/// What a motion is to an operator.
enum class MotionKind {
    Exclusive, ///< Up to but not including where it goes (w, b, 0, h, l)
    Inclusive, ///< Including where it goes (e, $, f, t, %)
    Linewise,  ///< Whole lines (j, k, gg, G, +, -)
};

/// The kind of `motion` (a name as in Parsed::motion); text objects are
/// inclusive except the linewise paragraph objects.
MotionKind motionKind(const std::string &motion);

class Parser {
public:
    enum class Status {
        NeedMore, ///< A prefix of a command: give the next key
        Done,     ///< result() is a complete command
        Invalid,  ///< Not a command: the keys are dropped (vim beeps)
    };

    explicit Parser(ParseMode mode = ParseMode::Normal)
        : _mode{mode} {}

    void mode(ParseMode mode) {
        _mode = mode;
        reset();
    }

    /// The next key. After Done or Invalid the parser starts over.
    Status key(const KeyEvent &key);

    /// The command, after Done.
    const Parsed &result() const {
        return _result;
    }

    /// Forgets a half-typed command.
    void reset();

    /// What is typed of the command so far (vim's showcmd).
    std::string pending() const;

    /// r is waiting for the character to replace with (the cursor is an
    /// underline then, as in vim).
    bool waitsForReplacement() const {
        return _state == State::Argument && _pendingName == "r";
    }

    /// A count is being typed (so that 0 is a digit, not the motion).
    bool hasPendingCount() const {
        return _count1 > 0 || _count2 > 0;
    }

private:
    enum class State {
        Start,
        Register, ///< After "
        AfterOp,  ///< After an operator: count, motion, object or itself
        Prefix,   ///< After g (or z, [, ]): its second key
        Object,   ///< After i or a: the object's character
        Argument, ///< After f, t, r, m, ...: the character
    };

    Status done();
    Status invalid();
    Status motionOrCommand(const std::string &name);

    ParseMode _mode;
    State _state = State::Start;
    State _afterPrefix = State::Start; ///< Where a g-prefixed name goes
    std::string _prefix;               ///< "g" while State::Prefix
    std::string _pendingName; ///< Waiting for an argument or an object char
    int _count1 = 0;
    int _count2 = 0;
    Parsed _result;
    Parsed _building;
};

} // namespace vim
