#include "modes/vim/vimparser.h"
#include "text/displaycolumns.h"
#include <algorithm>
#include <array>
#include <string_view>

namespace vim {

namespace {

constexpr auto operators =
    std::array<std::string_view, 6>{"d", "c", "y", "<", ">", "="};
constexpr auto gOperators = std::array<std::string_view, 3>{"g~", "gu", "gU"};

/// Motions that are one key.
constexpr auto motions = std::array<std::string_view, 29>{
    "h", "j", "k", "l", "w", "W", "b", "B", "e", "E", "0", "^", "$", "G", "%",
    "{", "}", "(", ")", "+", "-", "_", "|", ";", ",", "n", "N", "*", "#"};
/// Motions after g.
constexpr auto gMotions = std::array<std::string_view, 8>{
    "gg", "ge", "gE", "g_", "gj", "gk", "g0", "g$"};
/// Motions with a character after them.
constexpr auto argumentMotions =
    std::array<std::string_view, 6>{"f", "F", "t", "T", "'", "`"};
/// The screen motions (H, M, L).
constexpr auto screenMotions = std::array<std::string_view, 3>{"H", "M", "L"};

/// Commands that are one key, in normal mode.
constexpr auto commands = std::array<std::string_view, 21>{
    "x", "X", "p", "P", "J", "u", "U", ".", "~", "i", "a",
    "I", "A", "o", "O", "s", "S", "C", "D", "Y", "R"};
/// Commands with a character after them.
constexpr auto argumentCommands =
    std::array<std::string_view, 3>{"r", "m", "@"};
/// Commands after g.
constexpr auto gCommands =
    std::array<std::string_view, 6>{"gv", "gJ", "gi", "gp", "gP", "gd"};

/// In visual mode these act on the selection at once.
constexpr auto visualCommands = std::array<std::string_view, 17>{"x",
                                                                 "X",
                                                                 "d",
                                                                 "D",
                                                                 "c",
                                                                 "C",
                                                                 "s",
                                                                 "S",
                                                                 "y",
                                                                 "Y",
                                                                 "<",
                                                                 ">",
                                                                 "=",
                                                                 "~",
                                                                 "u",
                                                                 "U",
                                                                 "J"};
constexpr auto visualOtherCommands =
    std::array<std::string_view, 8>{"o", "O", "p", "P", "I", "A", "v", "V"};

/// The characters of text objects, with the name they get (i) is i().
constexpr auto objectNames = std::array<std::pair<char, char>, 21>{{
    {'w', 'w'}, {'W', 'W'}, {'s', 's'}, {'p', 'p'},   {'(', '('}, {')', '('},
    {'b', '('}, {'[', '['}, {']', '['}, {'{', '{'},   {'}', '{'}, {'B', '{'},
    {'<', '<'}, {'>', '<'}, {'"', '"'}, {'\'', '\''}, {'`', '`'}, {'t', 't'},
    {'.', '.'}, {',', ','}, {';', ';'},
}};

template <size_t N>
bool contains(const std::array<std::string_view, N> &list,
              std::string_view name) {
    return std::find(list.begin(), list.end(), name) != list.end();
}

/// The name a special key has as a motion or command, or empty.
std::string specialName(const KeyEvent &key) {
    if (key.modifiers == Modifiers::None) {
        switch (key.key) {
        case Key::Left:
        case Key::Backspace:
            return "h";
        case Key::Right:
        case Key::Space:
            return "l";
        case Key::Up:
            return "k";
        case Key::Down:
            return "j";
        case Key::Home:
            return "0";
        case Key::End:
            return "$";
        case Key::Delete:
            return "x";
        default:
            break;
        }
    }
    if (key.key == Key::Text && key.modifiers == Modifiers::None &&
        key.symbol == '\n') {
        return "<cr>";
    }
    if (key.key == Key::KeyCombination && key.modifiers == Modifiers::Ctrl) {
        switch (static_cast<char>(static_cast<uint32_t>(key.symbol))) {
        case 'R':
            return "<C-r>";
        case 'Q':
            return "<C-q>";
        default:
            break;
        }
    }
    return {};
}

/// The text of a key that types a character, or 0.
char32_t character(const KeyEvent &key) {
    if (key.key != Key::Text || key.modifiers != Modifiers::None) {
        return 0;
    }
    // The code point (converting a Utf8Char to a number packs its bytes).
    return static_cast<char32_t>(codePoint(key.symbol));
}

} // namespace

std::string toUtf8(char32_t c) {
    auto ret = std::string{};
    if (c < 0x80) {
        ret += static_cast<char>(c);
    }
    else if (c < 0x800) {
        ret += static_cast<char>(0xC0 | (c >> 6));
        ret += static_cast<char>(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000) {
        ret += static_cast<char>(0xE0 | (c >> 12));
        ret += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        ret += static_cast<char>(0x80 | (c & 0x3F));
    }
    else {
        ret += static_cast<char>(0xF0 | (c >> 18));
        ret += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        ret += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        ret += static_cast<char>(0x80 | (c & 0x3F));
    }
    return ret;
}

namespace {

std::string utf8(char32_t c) {
    return toUtf8(c);
}

} // namespace

MotionKind motionKind(const std::string &motion) {
    if (motion.size() == 2 && (motion[0] == 'i' || motion[0] == 'a')) {
        return motion[1] == 'p' ? MotionKind::Linewise : MotionKind::Inclusive;
    }
    static constexpr auto linewise = std::array<std::string_view, 12>{
        "j", "k", "gg", "G", "+", "-", "_", "'", "H", "M", "L", "gj"};
    static constexpr auto inclusive = std::array<std::string_view, 9>{
        "e", "E", "ge", "gE", "$", "f", "t", "%", "`"};
    if (contains(linewise, motion) || motion == "gk") {
        return MotionKind::Linewise;
    }
    if (contains(inclusive, motion) || motion == "g_" || motion == ";" ||
        motion == ",") {
        return MotionKind::Inclusive;
    }
    return MotionKind::Exclusive;
}

void Parser::reset() {
    _state = State::Start;
    _afterPrefix = State::Start;
    _prefix.clear();
    _pendingName.clear();
    _count1 = 0;
    _count2 = 0;
    _building = Parsed{};
}

std::string Parser::pending() const {
    auto ret = std::string{};
    for (auto &key : _building.keys) {
        if (auto c = character(key)) {
            ret += utf8(c);
        }
        else if (auto name = specialName(key); !name.empty()) {
            ret += name;
        }
    }
    return ret;
}

Parser::Status Parser::done() {
    auto count = 0;
    if (_count1 || _count2) {
        count = std::max(1, _count1) * std::max(1, _count2);
    }
    _building.count = std::min(count, 99999);
    _result = std::move(_building);
    reset();
    return Status::Done;
}

Parser::Status Parser::invalid() {
    reset();
    return Status::Invalid;
}

Parser::Status Parser::motionOrCommand(const std::string &name) {
    const auto inOp =
        _state == State::AfterOp ||
        (_state == State::Prefix && _afterPrefix == State::AfterOp);
    const auto visual = _mode == ParseMode::Visual;

    // An operator after an operator: the same one doubles it (dd, gUU).
    if (inOp) {
        const auto &op = _building.op;
        const auto doubled =
            name == op || (op.size() == 2 && op[0] == 'g' &&
                           (name == std::string{op[1]} || name == op));
        if (doubled) {
            _building.doubled = true;
            return done();
        }
    }

    if (!inOp && !visual &&
        (contains(operators, name) || contains(gOperators, name))) {
        _building.op = name;
        _state = State::AfterOp;
        return Status::NeedMore;
    }

    if (inOp && name == "<cr>") {
        _building.motion = "+"; // d<cr> is d+
        return done();
    }
    if (contains(motions, name) || contains(gMotions, name) ||
        contains(screenMotions, name)) {
        _building.motion = name;
        return done();
    }
    if (contains(argumentMotions, name)) {
        _pendingName = name;
        _building.motion = name;
        _state = State::Argument;
        return Status::NeedMore;
    }

    if (inOp) {
        return invalid(); // An operator wants a motion or an object.
    }

    if (visual) {
        if (contains(visualCommands, name) || contains(gOperators, name) ||
            contains(visualOtherCommands, name) || name == "<C-q>" ||
            name == "<C-r>" || name == "/" || name == "?") {
            _building.command = name;
            return done();
        }
        if (name == "r") {
            _pendingName = name;
            _building.command = name;
            _state = State::Argument;
            return Status::NeedMore;
        }
        return invalid();
    }

    if (contains(commands, name) || contains(gCommands, name) || name == "v" ||
        name == "V" || name == "<C-q>" || name == "<C-r>" || name == "<cr>" ||
        name == "/" || name == "?") {
        _building.command = name;
        return done();
    }
    if (contains(argumentCommands, name)) {
        _pendingName = name;
        _building.command = name;
        _state = State::Argument;
        return Status::NeedMore;
    }
    return invalid();
}

Parser::Status Parser::key(const KeyEvent &key) {
    if (key.key == Key::Escape) {
        // Escape alone is a command (back to normal mode); in a command it
        // cancels it.
        if (_state == State::Start && _building.keys.empty()) {
            _building.keys.push_back(key);
            _building.command = "<esc>";
            return done();
        }
        return invalid();
    }
    _building.keys.push_back(key);
    const auto c = character(key);
    const auto special = specialName(key);

    switch (_state) {
    case State::Register:
        if (!c) {
            return invalid();
        }
        _building.reg = c;
        _state = State::Start;
        return Status::NeedMore;

    case State::Argument:
        if (!c) {
            return invalid();
        }
        _building.argument = c;
        return done();

    case State::Object: {
        auto it = std::find_if(
            objectNames.begin(), objectNames.end(), [c](auto &pair) {
                return static_cast<char32_t>(pair.first) == c;
            });
        if (it == objectNames.end()) {
            return invalid();
        }
        _building.motion = _pendingName + std::string{it->second};
        _building.isObject = true;
        return done();
    }

    case State::Prefix: {
        if (!c) {
            return invalid();
        }
        auto name = _prefix + utf8(c);
        _state = _afterPrefix;
        _prefix.clear();
        return motionOrCommand(name);
    }

    case State::Start:
    case State::AfterOp: {
        if (!special.empty()) {
            return motionOrCommand(special);
        }
        if (!c) {
            return invalid();
        }
        // Counts: 0 is the motion unless a count is being typed.
        auto &count = _state == State::Start ? _count1 : _count2;
        if (c >= '0' && c <= '9' && (c != '0' || count > 0)) {
            count = std::min(count * 10 + static_cast<int>(c - '0'), 99999);
            return Status::NeedMore;
        }
        if (c == '"' && _state == State::Start && !_building.reg &&
            _count1 == 0) {
            _state = State::Register;
            return Status::NeedMore;
        }
        if (c == 'g') {
            _afterPrefix = _state;
            _prefix = "g";
            _state = State::Prefix;
            return Status::NeedMore;
        }
        // Text objects after an operator, or in visual mode.
        if ((c == 'i' || c == 'a') &&
            (_state == State::AfterOp || _mode == ParseMode::Visual)) {
            _pendingName = utf8(c);
            _state = State::Object;
            return Status::NeedMore;
        }
        return motionOrCommand(utf8(c));
    }
    }
    return invalid();
}

} // namespace vim
