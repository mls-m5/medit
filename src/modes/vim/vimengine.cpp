#include "modes/vim/vimengine.h"
#include "core/registers.h"
#include "files/ifile.h"
#include "modes/vim/vimmodes.h"
#include "modes/vim/vimstate.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "script/indent.h"
#include "script/standardcommands.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "text/displaycolumns.h"
#include "text/search.h"
#include "text/utf8caseconversion.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <algorithm>
#include <cctype>
#include <limits>

namespace vim {

namespace {

// ---- Reading the text ----------------------------------------------------

/// The text of a buffer as vim sees it: lines of characters, with a newline
/// at the end of each (as column len()).
struct Text {
    const Buffer &buffer;

    size_t lines() const {
        return buffer.lines().size();
    }
    size_t len(size_t y) const {
        return y < lines() ? buffer.lineAt(y).size() : 0;
    }
    /// The character, or '\n' at the end of the line.
    char32_t at(Position p) const {
        if (p.y() >= lines()) {
            return '\n';
        }
        auto line = buffer.lineAt(p.y());
        if (p.x() >= line.size()) {
            return '\n';
        }
        return static_cast<char32_t>(codePoint(line.at(p.x()).c));
    }
    bool isEmpty(size_t y) const {
        return len(y) == 0;
    }
    /// Empty or only blanks: a paragraph's edge for ip and ap (not for {
    /// and }, which want an empty line).
    bool isBlank(size_t y) const {
        for (size_t x = 0; x < len(y); ++x) {
            const auto c = at({x, y});
            if (c != ' ' && c != '\t') {
                return false;
            }
        }
        return true;
    }
    Position lastChar(size_t y) const {
        const auto l = len(y);
        return {l ? l - 1 : 0, y};
    }
    Position end() const {
        return {len(lines() - 1), lines() - 1};
    }
    /// The next position, also onto the newline (column len).
    std::optional<Position> next(Position p) const {
        if (p.x() < len(p.y())) {
            return Position{p.x() + 1, p.y()};
        }
        if (p.y() + 1 < lines()) {
            return Position{0, p.y() + 1};
        }
        return std::nullopt;
    }
    std::optional<Position> prev(Position p) const {
        if (p.x() > 0) {
            return Position{p.x() - 1, p.y()};
        }
        if (p.y() > 0) {
            return Position{len(p.y() - 1), p.y() - 1};
        }
        return std::nullopt;
    }
    size_t firstNonBlank(size_t y) const {
        size_t x = 0;
        while (x < len(y) && (at({x, y}) == ' ' || at({x, y}) == '\t')) {
            ++x;
        }
        return x < len(y) ? x : (len(y) ? len(y) - 1 : 0);
    }
};

bool isBlank(char32_t c) {
    return c == ' ' || c == '\t' || c == '\n';
}

/// Vim's character classes: 0 blank, 1 punctuation, 2 word.
int charClass(char32_t c, bool big) {
    if (isBlank(c)) {
        return 0;
    }
    if (big) {
        return 2;
    }
    if (c == '_' || (c < 128 && std::isalnum(static_cast<int>(c))) ||
        c >= 0x80) {
        return 2;
    }
    return 1;
}

// ---- Word motions, as vim's fwd_word, bck_word, end_word, bckend_word ----

/// w, W: the start of the next word; an empty line is a word. At the end of
/// the buffer: the end (for an operator) or the last character.
Position forwardWord(const Text &text, Position p, bool big, bool *atEnd) {
    const auto start = charClass(text.at(p), big);
    if (start != 0) {
        while (p.x() < text.len(p.y()) && charClass(text.at(p), big) == start) {
            p = Position{p.x() + 1, p.y()};
        }
    }
    while (true) {
        if (p.x() >= text.len(p.y())) {
            if (p.y() + 1 >= text.lines()) {
                if (atEnd) {
                    *atEnd = true;
                }
                return p; // The end of the buffer.
            }
            p = Position{0, p.y() + 1};
            if (text.isEmpty(p.y())) {
                return p;
            }
            continue;
        }
        if (charClass(text.at(p), big) != 0) {
            return p;
        }
        p = Position{p.x() + 1, p.y()};
    }
}

/// b, B.
std::optional<Position> backWord(const Text &text, Position p, bool big) {
    auto prev = text.prev(p);
    if (!prev) {
        return std::nullopt;
    }
    p = *prev;
    while (charClass(text.at(p), big) == 0) {
        if (text.isEmpty(p.y()) && p.x() == 0) {
            return p; // An empty line is a word.
        }
        auto before = text.prev(p);
        if (!before) {
            return p;
        }
        p = *before;
    }
    const auto cls = charClass(text.at(p), big);
    while (p.x() > 0 && charClass(text.at({p.x() - 1, p.y()}), big) == cls) {
        p = Position{p.x() - 1, p.y()};
    }
    return p;
}

/// e, E: the end of this or the next word (empty lines are skipped).
std::optional<Position> endWord(const Text &text, Position p, bool big) {
    auto next = text.next(p);
    if (!next) {
        return std::nullopt;
    }
    p = *next;
    while (charClass(text.at(p), big) == 0) {
        auto after = text.next(p);
        if (!after) {
            return text.lastChar(p.y());
        }
        p = *after;
    }
    const auto cls = charClass(text.at(p), big);
    while (p.x() + 1 < text.len(p.y()) &&
           charClass(text.at({p.x() + 1, p.y()}), big) == cls) {
        p = Position{p.x() + 1, p.y()};
    }
    return p;
}

/// ge, gE: the end of the word before.
std::optional<Position> backEndWord(const Text &text, Position p, bool big) {
    const auto cls = charClass(text.at(p), big);
    if (cls == 0) {
        // On a blank or an empty line: from the character before it.
        auto prev = text.prev(p);
        if (!prev) {
            return std::nullopt;
        }
        p = *prev;
        while (charClass(text.at(p), big) == 0) {
            if (text.isEmpty(p.y())) {
                return p;
            }
            auto before = text.prev(p);
            if (!before) {
                return Position{0, 0};
            }
            p = *before;
        }
        return p;
    }
    // Off the word the cursor is in.
    while (cls != 0 && charClass(text.at(p), big) == cls) {
        auto prev = text.prev(p);
        if (!prev) {
            return std::nullopt;
        }
        p = *prev;
    }
    // Over blanks; an empty line is where it stops.
    while (charClass(text.at(p), big) == 0) {
        if (text.isEmpty(p.y())) {
            return p;
        }
        auto prev = text.prev(p);
        if (!prev) {
            return Position{0, 0};
        }
        p = *prev;
    }
    return p;
}

/// cw on a word: the end of this word (cw is ce, but stays in the word).
Position endOfThisWord(const Text &text, Position p, bool big) {
    const auto cls = charClass(text.at(p), big);
    while (p.x() + 1 < text.len(p.y()) &&
           charClass(text.at({p.x() + 1, p.y()}), big) == cls) {
        p = Position{p.x() + 1, p.y()};
    }
    return p;
}

/// The column j and k go to on line y.
size_t verticalColumn(const Text &text, State &state, size_t y) {
    if (state.wantsEnd) {
        return text.lastChar(y).x();
    }
    return std::min(state.wantedColumn, text.lastChar(y).x());
}

/// Keeps the wanted column up to date with where the cursor is now.
void updateWantedColumn(State &state, Position cursor) {
    if (cursor != state.wantedAt) {
        state.wantedColumn = cursor.x();
        state.wantsEnd = false;
    }
}

std::optional<Position> findInLine(const Text &text,
                                   Position p,
                                   const std::string &kind,
                                   char32_t c,
                                   int count,
                                   bool repeating) {
    const auto forward = kind == "f" || kind == "t";
    const auto till = kind == "t" || kind == "T";
    auto x = static_cast<long>(p.x());
    const auto len = static_cast<long>(text.len(p.y()));
    // ; after t does not stay before the character it stopped at.
    if (repeating && till) {
        x += forward ? 1 : -1;
    }
    for (int i = 0; i < count; ++i) {
        do {
            x += forward ? 1 : -1;
        } while (x >= 0 && x < len &&
                 text.at({static_cast<size_t>(x), p.y()}) != c);
        if (x < 0 || x >= len) {
            return std::nullopt;
        }
    }
    if (till) {
        x += forward ? -1 : 1;
    }
    return Position{static_cast<size_t>(x), p.y()};
}

std::optional<Position> paragraph(const Text &text,
                                  Position p,
                                  int count,
                                  bool forward) {
    auto y = static_cast<long>(p.y());
    const auto last = static_cast<long>(text.lines()) - 1;
    for (int i = 0; i < count; ++i) {
        // Over empty lines, then to the next empty line.
        while (y >= 0 && y <= last && text.isEmpty(static_cast<size_t>(y))) {
            y += forward ? 1 : -1;
        }
        while (y >= 0 && y <= last && !text.isEmpty(static_cast<size_t>(y))) {
            y += forward ? 1 : -1;
        }
        if (y < 0) {
            return Position{0, 0};
        }
        if (y > last) {
            return text.lastChar(static_cast<size_t>(last));
        }
    }
    return Position{0, static_cast<size_t>(y)};
}

/// %: the first bracket at or after `p` on its line, and the one that
/// matches it (with nesting, over lines).
std::optional<Position> matchingBracket(const Text &text, Position p) {
    static constexpr auto pairs = std::array<std::pair<char32_t, char32_t>, 3>{
        {{'(', ')'}, {'[', ']'}, {'{', '}'}}};
    auto x = p.x();
    const auto len = text.len(p.y());
    for (; x < len; ++x) {
        const auto c = text.at({x, p.y()});
        if (std::any_of(pairs.begin(), pairs.end(), [c](auto &pair) {
                return pair.first == c || pair.second == c;
            })) {
            break;
        }
    }
    if (x >= len) {
        return std::nullopt;
    }
    const auto c = text.at({x, p.y()});
    for (auto [open, close] : pairs) {
        if (c != open && c != close) {
            continue;
        }
        const auto forward = c == open;
        auto depth = 0;
        auto at = std::optional<Position>{Position{x, p.y()}};
        while ((at = forward ? text.next(*at) : text.prev(*at))) {
            const auto d = text.at(*at);
            if (d == c) {
                ++depth;
            }
            else if (d == (forward ? close : open)) {
                if (depth == 0) {
                    return at;
                }
                --depth;
            }
        }
    }
    return std::nullopt;
}

int countOr(const Parsed &command, int value) {
    return command.count ? command.count : value;
}

// ---- Text objects
// ------------------------------------------------------------

/// iw, aw, iW, aW: count words, a word being a run of one class (also of
/// blanks for iw).
std::optional<Range> wordObject(
    const Text &text, Position p, bool around, bool big, int count) {
    const auto y = p.y();
    const auto len = text.len(y);
    if (len == 0) {
        return Range{{0, y}, {0, y}, false};
    }
    auto runStart = [&](size_t x) {
        const auto cls = charClass(text.at({x, y}), big);
        while (x > 0 && charClass(text.at({x - 1, y}), big) == cls) {
            --x;
        }
        return x;
    };
    auto runEnd = [&](size_t x) { // Exclusive
        const auto cls = charClass(text.at({x, y}), big);
        while (x < len && charClass(text.at({x, y}), big) == cls) {
            ++x;
        }
        return x;
    };
    auto begin = runStart(p.x());
    auto end = p.x();
    const auto startsOnBlank = charClass(text.at(p), big) == 0;
    for (int i = 0; i < count && end < len; ++i) {
        end = runEnd(end);
        if (around && end < len) {
            // aw: the word and the blanks after it (or a blank run and the
            // word after it).
            if (startsOnBlank == (charClass(text.at({end, y}), big) != 0)) {
                end = runEnd(end);
            }
        }
    }
    if (around && !startsOnBlank && end >= len) {
        // No blanks after the word: the blanks before it, unless they are
        // the line's indentation.
        auto before = begin;
        while (before > 0 && charClass(text.at({before - 1, y}), big) == 0) {
            --before;
        }
        if (before > 0) {
            begin = before;
        }
    }
    return Range{{begin, y}, {end, y}, false};
}

/// i(, a(, i[, ... : the pair around the cursor.
std::optional<Range> pairObject(
    const Text &text, Position p, char32_t open, char32_t close, bool around) {
    // Back to the opening one that is not closed before the cursor.
    auto depth = 0;
    auto at = std::optional<Position>{p};
    if (text.at(p) == close) {
        at = text.prev(p);
    }
    std::optional<Position> begin;
    while (at) {
        const auto c = text.at(*at);
        if (c == close && *at != p) {
            ++depth;
        }
        else if (c == open) {
            if (depth == 0) {
                begin = *at;
                break;
            }
            --depth;
        }
        at = text.prev(*at);
    }
    if (!begin) {
        // Not inside a pair: the next one after the cursor (vim 9).
        for (auto next = text.next(p); next; next = text.next(*next)) {
            if (text.at(*next) == open) {
                begin = *next;
                break;
            }
        }
        if (!begin) {
            return std::nullopt;
        }
    }
    depth = 0;
    std::optional<Position> end;
    for (auto at = text.next(*begin); at; at = text.next(*at)) {
        const auto c = text.at(*at);
        if (c == open) {
            ++depth;
        }
        else if (c == close) {
            if (depth == 0) {
                end = *at;
                break;
            }
            --depth;
        }
    }
    if (!end) {
        return std::nullopt;
    }
    if (around) {
        return Range{*begin, *text.next(*end), false};
    }
    return Range{*text.next(*begin), *end, false};
}

/// i", a", i', i`: the quotes around (or after) the cursor on its line.
std::optional<Range> quoteObject(const Text &text,
                                 Position p,
                                 char32_t quote,
                                 bool around) {
    const auto y = p.y();
    const auto len = text.len(y);
    auto quotes = std::vector<size_t>{};
    for (size_t x = 0; x < len; ++x) {
        if (text.at({x, y}) == quote) {
            quotes.push_back(x);
        }
    }
    for (size_t i = 0; i + 1 < quotes.size(); i += 2) {
        const auto open = quotes[i];
        const auto close = quotes[i + 1];
        if (p.x() <= close) {
            if (!around) {
                return Range{{open + 1, y}, {close, y}, false};
            }
            auto end = close + 1;
            auto begin = open;
            // With the blanks after it, or else before it.
            if (end < len && isBlank(text.at({end, y}))) {
                while (end < len && isBlank(text.at({end, y}))) {
                    ++end;
                }
            }
            else {
                while (begin > 0 && isBlank(text.at({begin - 1, y}))) {
                    --begin;
                }
            }
            return Range{{begin, y}, {end, y}, false};
        }
    }
    return std::nullopt;
}

/// ip, ap: lines.
std::optional<Range> paragraphObject(const Text &text,
                                     Position p,
                                     bool around) {
    const auto empty = text.isBlank(p.y());
    auto begin = p.y();
    auto end = p.y();
    while (begin > 0 && text.isBlank(begin - 1) == empty) {
        --begin;
    }
    while (end + 1 < text.lines() && text.isBlank(end + 1) == empty) {
        ++end;
    }
    if (around) {
        while (end + 1 < text.lines() && text.isBlank(end + 1) != empty) {
            ++end;
        }
    }
    return Range{{0, begin}, {0, end}, true};
}

std::optional<Range> textObject(const Text &text,
                                Position p,
                                const Parsed &command) {
    const auto &name = command.motion;
    const auto around = name[0] == 'a';
    const auto kind = name[1];
    const auto count = countOr(command, 1);
    switch (kind) {
    case 'w':
        return wordObject(text, p, around, false, count);
    case 'W':
        return wordObject(text, p, around, true, count);
    case '(':
        return pairObject(text, p, '(', ')', around);
    case '[':
        return pairObject(text, p, '[', ']', around);
    case '{':
        return pairObject(text, p, '{', '}', around);
    case '<':
        return pairObject(text, p, '<', '>', around);
    case '"':
    case '\'':
    case '`':
        return quoteObject(text, p, static_cast<char32_t>(kind), around);
    case 'p':
        return paragraphObject(text, p, around);
    default:
        return std::nullopt;
    }
}

// ---- Registers -------------------------------------------------------------

void storeRegister(IEnvironment &env,
                   char32_t name,
                   const std::string &text,
                   bool linewise,
                   bool isYank) {
    auto &registers = env.registers();
    if (name == '_') {
        return; // The black hole.
    }
    if (name >= 'A' && name <= 'Z') {
        const auto lower = static_cast<char>(name - 'A' + 'a');
        auto old = registers.load(lower);
        registers.save(lower, old.value + text, linewise || old.isLine);
        registers.save(standardRegister, old.value + text, linewise);
        return;
    }
    if (name && name != '"') {
        registers.save(static_cast<char>(name), text, linewise);
    }
    registers.save(standardRegister, text, linewise);
    if (isYank) {
        if (!name || name == '"') {
            registers.save('0', text, linewise);
        }
        return;
    }
    // Deletes of lines shift "1 to "9; small deletes go to "-.
    if (linewise || text.find('\n') != std::string::npos) {
        for (char r = '9'; r > '1'; --r) {
            auto previous = registers.load(static_cast<char>(r - 1));
            registers.save(r, previous.value, previous.isLine);
        }
        registers.save('1', text, linewise);
    }
    else {
        registers.save('-', text, false);
    }
}

Registers::Register loadRegister(IEnvironment &env, char32_t name) {
    if (name >= 'A' && name <= 'Z') {
        name = name - 'A' + 'a';
    }
    return env.registers().load(name ? static_cast<char>(name)
                                     : standardRegister);
}

// ---- Changing the text
// -------------------------------------------------------

Cursor at(Buffer &buffer, Position p) {
    return Cursor{buffer, p};
}

/// The characters of a range, for a register and for deleting.
std::pair<Position, Position> charRange(const Text &text, const Range &range) {
    if (!range.linewise) {
        return {range.begin, range.end};
    }
    // Whole lines, and their newline (or the one before the last line).
    const auto last = range.end.y();
    if (last + 1 < text.lines()) {
        return {{0, range.begin.y()}, {0, last + 1}};
    }
    if (range.begin.y() > 0) {
        return {{text.len(range.begin.y() - 1), range.begin.y() - 1},
                {text.len(last), last}};
    }
    return {{0, 0}, {text.len(last), last}};
}

std::string rangeText(Buffer &buffer, const Text &text, const Range &range) {
    if (range.linewise) {
        auto ret = std::string{};
        for (auto y = range.begin.y(); y <= range.end.y(); ++y) {
            ret += std::string{FString{buffer.lineAt(y)}} + "\n";
        }
        return ret;
    }
    auto [begin, end] = charRange(text, range);
    return toString(CursorRange{at(buffer, begin), at(buffer, end)});
}

void eraseRange(Buffer &buffer, const Text &text, const Range &range) {
    auto [begin, end] = charRange(text, range);
    erase(CursorRange{at(buffer, begin), at(buffer, end)});
}

/// The cursor, kept on a character in normal mode.
Position clampNormal(const Text &text, Position p) {
    const auto y = std::min(p.y(), text.lines() - 1);
    return {std::min(p.x(), text.lastChar(y).x()), y};
}

void setCursor(Editor &editor, State &state, Position p, bool keepWanted) {
    auto text = Text{editor.buffer()};
    p = clampNormal(text, p);
    editor.cursor(at(editor.buffer(), p));
    if (!keepWanted) {
        state.wantedColumn = p.x();
        state.wantsEnd = false;
    }
    state.wantedAt = p;
}

void changeCase(Buffer &buffer,
                const Range &range,
                const std::string &op,
                const Text &text) {
    auto [begin, end] = charRange(text, range);
    auto cursorRange = CursorRange{at(buffer, begin), at(buffer, end)};
    auto content = FString{toString(cursorRange)};
    auto changed = op == "gu"   ? toLower(content)
                   : op == "gU" ? toUpper(content)
                                : toggleCase(content);
    if (changed != content) {
        replace(cursorRange, changed);
    }
}

void shiftLines(Buffer &buffer,
                size_t first,
                size_t last,
                bool right,
                int times,
                const std::string &unit = "    ") {
    for (auto y = first; y <= last && y < buffer.lines().size(); ++y) {
        const auto text = Text{buffer};
        if (text.isEmpty(y)) {
            continue; // Vim does not indent empty lines.
        }
        for (int i = 0; i < times; ++i) {
            if (right) {
                insert(at(buffer, {0, y}), FString{unit});
                continue;
            }
            // One step of spaces or a tab off the indentation.
            auto remove = size_t{0};
            const auto t = Text{buffer};
            while (remove < unit.size() && remove < t.len(y) &&
                   t.at({remove, y}) == ' ') {
                ++remove;
            }
            if (remove == 0 && t.len(y) && t.at({0, y}) == '\t') {
                remove = 1;
            }
            if (remove) {
                erase(CursorRange{at(buffer, {0, y}), at(buffer, {remove, y})});
            }
        }
    }
}

std::string indentationOf(const Text &text, size_t y) {
    auto ret = std::string{};
    for (size_t x = 0; x < text.len(y); ++x) {
        const auto c = text.at({x, y});
        if (c != ' ' && c != '\t') {
            break;
        }
        ret += static_cast<char>(c);
    }
    return ret;
}

/// Enters insert mode at `p` for an insert that `command` started.
void startInsert(Editor &editor,
                 State &state,
                 const Parsed &command,
                 Position p) {
    // The change and its insert are one undo step.
    editor.mode(createVimInsertMode(), false);
    editor.cursor(at(editor.buffer(), p));
    state.insertCount = command.count > 1 ? command.count : 0;
    state.insertKeys.clear();
}

// ---- Undo
// --------------------------------------------------------------------

/// Where the edits of the last major step began (vim puts the cursor
/// there after u), or nothing without edits.
std::optional<Position> lastChangeStart(Buffer &buffer) {
    auto &items = buffer.history().items();
    auto ret = std::optional<Position>{};
    bool first = true;
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        if (it->isMarker()) {
            continue;
        }
        if (!first && it->isMajor) {
            break;
        }
        first = false;
        auto p = it->edit.position.pos();
        // An edit at the end of a line changed the lines after it (dd of
        // the last line): the cursor goes to the first of them.
        const auto &lines = buffer.lines();
        if (p.y() < lines.size() && p.x() >= lines.at(p.y()).size() &&
            !it->edit.from.empty() && it->edit.from.front().c == '\n') {
            // Once the undo has put it back; the first non-blank (below).
            p = Position{std::numeric_limits<size_t>::max(), p.y() + 1};
        }
        if (!ret || p.y() < ret->y() ||
            (p.y() == ret->y() && p.x() < ret->x())) {
            ret = p;
        }
    }
    return ret;
}

bool isChange(const Parsed &command) {
    if (!command.op.empty()) {
        return command.op != "y";
    }
    static const auto changes = std::array<std::string_view, 21>{
        "x", "X", "p", "P", "J", "~", "r",  "s",  "S",  "C", "D",
        "i", "a", "I", "A", "o", "O", "gJ", "gp", "gP", "R"};
    return std::find(changes.begin(), changes.end(), command.command) !=
           changes.end();
}

bool startsInsert(const Parsed &command) {
    if (command.op == "c") {
        return true;
    }
    static const auto inserts = std::array<std::string_view, 11>{
        "i", "a", "I", "A", "o", "O", "s", "S", "C", "R", "gi"};
    return std::find(inserts.begin(), inserts.end(), command.command) !=
           inserts.end();
}

} // namespace

std::optional<Position> motionTarget(Editor &editor,
                                     State &state,
                                     const Parsed &command,
                                     Position from,
                                     bool forOperator) {
    const auto text = Text{editor.buffer()};
    const auto &m = command.motion;
    const auto count = countOr(command, 1);
    const auto y = from.y();

    if (m == "h") {
        if (from.x() == 0) {
            return std::nullopt;
        }
        return Position{from.x() - std::min<size_t>(from.x(), count), y};
    }
    if (m == "l") {
        const auto max = forOperator ? text.len(y) : text.lastChar(y).x();
        if (from.x() >= max) {
            return std::nullopt;
        }
        return Position{std::min(from.x() + count, max), y};
    }
    if (m == "0") {
        return Position{0, y};
    }
    if (m == "^") {
        return Position{text.firstNonBlank(y), y};
    }
    if (m == "|") {
        return Position{std::min<size_t>(count - 1, text.lastChar(y).x()), y};
    }
    if (m == "$" || m == "g_") {
        const auto line = std::min(y + count - 1, text.lines() - 1);
        if (y + count - 1 >= text.lines()) {
            return std::nullopt;
        }
        auto x = text.lastChar(line).x();
        if (m == "g_") {
            while (x > 0 && isBlank(text.at({x, line}))) {
                --x;
            }
        }
        if (m == "$") {
            state.wantsEnd = true;
        }
        return Position{x, line};
    }
    if (m == "j" || m == "k" || m == "gj" || m == "gk") {
        const auto down = m == "j" || m == "gj";
        if ((down && y + 1 >= text.lines()) || (!down && y == 0)) {
            return std::nullopt;
        }
        const auto line =
            down ? std::min(y + count, text.lines() - 1)
                 : (y >= static_cast<size_t>(count) ? y - count : 0);
        return Position{verticalColumn(text, state, line), line};
    }
    if (m == "+" || m == "-" || m == "_") {
        long line = static_cast<long>(y);
        if (m == "+") {
            line += count;
        }
        else if (m == "-") {
            line -= count;
        }
        else {
            line += count - 1;
        }
        if (line < 0 || line >= static_cast<long>(text.lines())) {
            return std::nullopt;
        }
        const auto l = static_cast<size_t>(line);
        return Position{text.firstNonBlank(l), l};
    }
    if (m == "G" || m == "gg") {
        auto line = command.count ? static_cast<size_t>(command.count) - 1
                                  : (m == "G" ? text.lines() - 1 : 0);
        line = std::min(line, text.lines() - 1);
        return Position{text.firstNonBlank(line), line};
    }
    if (m == "w" || m == "W") {
        const auto big = m == "W";
        auto p = from;
        for (int i = 0; i < count; ++i) {
            auto atEnd = false;
            const auto before = p;
            p = forwardWord(text, p, big, &atEnd);
            if (atEnd) {
                if (!forOperator) {
                    // At the last word: to the last character, if not there.
                    const auto last = text.lastChar(text.lines() - 1);
                    if (before == last) {
                        return std::nullopt;
                    }
                    return last;
                }
                return p;
            }
        }
        return p;
    }
    if (m == "b" || m == "B") {
        auto p = from;
        for (int i = 0; i < count; ++i) {
            auto next = backWord(text, p, m == "B");
            if (!next) {
                return i == 0 ? std::nullopt : std::optional{p};
            }
            p = *next;
        }
        return p;
    }
    if (m == "e" || m == "E") {
        auto p = from;
        for (int i = 0; i < count; ++i) {
            auto next = endWord(text, p, m == "E");
            if (!next) {
                return i == 0 ? std::nullopt : std::optional{p};
            }
            p = *next;
        }
        return p;
    }
    if (m == "ge" || m == "gE") {
        auto p = from;
        for (int i = 0; i < count; ++i) {
            auto next = backEndWord(text, p, m == "gE");
            if (!next) {
                return i == 0 ? std::nullopt : std::optional{p};
            }
            p = *next;
        }
        return p;
    }
    if (m == "f" || m == "F" || m == "t" || m == "T") {
        state.lastFind = m;
        state.lastFindChar = command.argument;
        return findInLine(text, from, m, command.argument, count, false);
    }
    if (m == ";" || m == ",") {
        if (state.lastFind.empty()) {
            return std::nullopt;
        }
        auto kind = state.lastFind;
        if (m == ",") {
            kind = kind == "f"   ? "F"
                   : kind == "F" ? "f"
                   : kind == "t" ? "T"
                                 : "t";
        }
        return findInLine(text, from, kind, state.lastFindChar, count, true);
    }
    if (m == "%") {
        if (command.count) {
            const auto line =
                std::min((command.count * text.lines() + 99) / 100,
                         text.lines()) -
                1;
            return Position{text.firstNonBlank(line), line};
        }
        return matchingBracket(text, from);
    }
    if (m == "}" || m == "{") {
        return paragraph(text, from, count, m == "}");
    }
    if (m == "H" || m == "M" || m == "L") {
        auto &view = editor.bufferView();
        const auto top = view.yScroll();
        const auto rows = std::max<size_t>(view.height(), 1);
        const auto bottom = std::min(top + rows, text.lines()) - 1;
        auto line = m == "H"   ? std::min(top + count - 1, bottom)
                    : m == "L" ? (bottom >= static_cast<size_t>(count - 1)
                                      ? std::max(top, bottom - (count - 1))
                                      : top)
                               : top + (bottom - top) / 2;
        return Position{text.firstNonBlank(line), line};
    }
    if (m == "'" || m == "`") {
        auto it = state.marks.find(command.argument);
        if (it == state.marks.end()) {
            return std::nullopt;
        }
        auto p = clampNormal(text, it->second);
        if (m == "'") {
            p = Position{text.firstNonBlank(p.y()), p.y()};
        }
        return p;
    }
    if (m == "n" || m == "N" || m == "*" || m == "#") {
        auto query = state.lastSearch;
        auto forward = state.lastSearchForward;
        auto wholeWord = state.lastSearchWholeWord;
        if (m == "*" || m == "#") {
            // The word under (or after) the cursor.
            auto object = wordObject(text, from, false, false, 1);
            if (!object || charClass(text.at(from), false) != 2) {
                return std::nullopt;
            }
            query = std::string{FString{
                toString(CursorRange{at(editor.buffer(), object->begin),
                                     at(editor.buffer(), object->end)})}};
            forward = m == "*";
            wholeWord = true;
            state.lastSearch = query;
            state.lastSearchForward = forward;
            state.lastSearchWholeWord = true;
            state.lastSearchOptions = SearchOptions{
                .matchCase = true, .wholeWord = true, .regex = false};
        }
        else if (m == "N") {
            forward = !forward;
        }
        if (query.empty()) {
            return std::nullopt;
        }
        auto options = state.lastSearchOptions;
        (void)wholeWord;
        const auto matches =
            Searcher{query, options}.findAll(editor.buffer().text());
        if (matches.empty()) {
            return std::nullopt;
        }
        auto p = from;
        for (int i = 0; i < count; ++i) {
            const SearchMatch *found = nullptr;
            if (forward) {
                for (auto &match : matches) {
                    if (match.line > p.y() ||
                        (match.line == p.y() && match.begin > p.x())) {
                        found = &match;
                        break;
                    }
                }
                if (!found) {
                    found = &matches.front(); // Around the end
                }
            }
            else {
                for (auto it = matches.rbegin(); it != matches.rend(); ++it) {
                    if (it->line < p.y() ||
                        (it->line == p.y() && it->begin < p.x())) {
                        found = &*it;
                        break;
                    }
                }
                if (!found) {
                    found = &matches.back();
                }
            }
            p = Position{found->begin, found->line};
        }
        return p;
    }
    return std::nullopt;
}

std::optional<Range> operatorRange(Editor &editor,
                                   State &state,
                                   const Parsed &command) {
    const auto text = Text{editor.buffer()};
    const auto cursor = editor.cursor().pos();
    const auto count = countOr(command, 1);

    if (command.doubled) {
        // dd, yy, >>: count lines from the cursor's.
        const auto last = cursor.y() + count - 1;
        if (last >= text.lines()) {
            return std::nullopt;
        }
        return Range{{0, cursor.y()}, {0, last}, true};
    }
    if (command.isObject) {
        return textObject(text, cursor, command);
    }

    // cw on a word is ce, within the word it is on.
    auto motion = command;
    if (command.op == "c" && (command.motion == "w" || command.motion == "W") &&
        !isBlank(text.at(cursor))) {
        const auto big = command.motion == "W";
        auto end = endOfThisWord(text, cursor, big);
        for (int i = 1; i < count; ++i) {
            auto next = endWord(text, end, big);
            if (!next) {
                break;
            }
            end = *next;
        }
        return Range{cursor, {end.x() + 1, end.y()}, false};
    }

    // dw and the like: when the last word moved over ends its line, the
    // end of that line is the end (vim's special case; dw does not join).
    if (command.motion == "w" || command.motion == "W") {
        const auto big = command.motion == "W";
        auto p = cursor;
        auto lineOfLast = cursor.y();
        auto atEnd = false;
        for (int i = 0; i < count && !atEnd; ++i) {
            lineOfLast = p.y();
            p = forwardWord(text, p, big, &atEnd);
        }
        if (!atEnd && p.y() > lineOfLast) {
            return Range{cursor, {text.len(lineOfLast), lineOfLast}, false};
        }
        if (atEnd) {
            return Range{cursor, p, false};
        }
        return Range{cursor, p, false};
    }

    auto target = motionTarget(editor, state, motion, cursor, true);
    if (!target) {
        return std::nullopt;
    }
    auto kind = motionKind(command.motion);
    if (command.motion == "`" || command.motion == "'") {
        kind = command.motion == "'" ? MotionKind::Linewise
                                     : MotionKind::Exclusive;
    }
    auto begin = cursor;
    auto end = *target;
    if (end.y() < begin.y() || (end.y() == begin.y() && end.x() < begin.x())) {
        std::swap(begin, end);
    }
    if (kind == MotionKind::Linewise) {
        return Range{{0, begin.y()}, {0, end.y()}, true};
    }
    if (kind == MotionKind::Inclusive) {
        return Range{
            begin, {std::min(end.x() + 1, text.len(end.y())), end.y()}, false};
    }
    // Exclusive: vim's rule when the end is at the start of a line.
    if (end.x() == 0 && end.y() > begin.y()) {
        if (begin.x() <= text.firstNonBlank(begin.y()) &&
            command.motion != "}" && command.motion != "{") {
            return Range{{0, begin.y()}, {0, end.y() - 1}, true};
        }
        return Range{begin, {text.len(end.y() - 1), end.y() - 1}, false};
    }
    return Range{begin, end, false};
}

bool run(std::shared_ptr<IEnvironment> env, const Parsed &command) {
    auto &editor = env->editor();
    auto &buffer = editor.buffer();
    auto &state = editor.vimState();
    const auto cursor = editor.cursor().pos();
    updateWantedColumn(state, cursor);
    const auto count = countOr(command, 1);

    // Remembered for `.`: the command; an insert's text is added when it
    // ends (see the vim insert mode).
    if (isChange(command) && command.command != "u") {
        state.undoCursors.push_back(cursor);
        if (state.undoCursors.size() > 1000) {
            state.undoCursors.erase(state.undoCursors.begin());
        }
    }
    if (isChange(command) && !state.isRepeating) {
        state.lastChange = command;
        state.lastChange.keys.clear();
        state.lastInsert.clear();
        state.isRecording = startsInsert(command);
    }

    // A motion alone moves the cursor.
    if (command.op.empty() && command.command.empty()) {
        auto target = motionTarget(editor, state, command, cursor, false);
        if (!target) {
            return false;
        }
        const auto vertical = command.motion == "j" || command.motion == "k" ||
                              command.motion == "gj" || command.motion == "gk";
        const auto keepEnd = command.motion == "$";
        setCursor(editor, state, *target, vertical);
        if (keepEnd) {
            state.wantsEnd = true;
        }
        return true;
    }

    const auto text = Text{buffer};

    // Operators.
    if (!command.op.empty()) {
        auto range = operatorRange(editor, state, command);
        if (!range) {
            return false;
        }
        const auto &op = command.op;
        if (!range->linewise && range->begin == range->end && op != "c") {
            return false; // Nothing to act on (dw on an empty line).
        }
        const auto content = rangeText(buffer, text, *range);
        if (op == "y") {
            storeRegister(*env, command.reg, content, range->linewise, true);
            if (range->linewise) {
                setCursor(editor, state, {cursor.x(), range->begin.y()}, true);
            }
            else {
                setCursor(editor, state, range->begin, false);
            }
            return true;
        }
        if (op == "d") {
            storeRegister(*env, command.reg, content, range->linewise, false);
            eraseRange(buffer, text, *range);
            const auto after = Text{buffer};
            if (range->linewise) {
                const auto line = std::min(range->begin.y(), after.lines() - 1);
                setCursor(
                    editor, state, {after.firstNonBlank(line), line}, false);
            }
            else {
                setCursor(editor, state, range->begin, false);
            }
            return true;
        }
        if (op == "c") {
            storeRegister(*env, command.reg, content, range->linewise, false);
            if (range->linewise) {
                // The lines become one line with the first one's indentation.
                const auto indent = indentationOf(text, range->begin.y());
                const auto first = range->begin.y();
                const auto last = range->end.y();
                replace(CursorRange{at(buffer, {0, first}),
                                    at(buffer, {text.len(last), last})},
                        FString{indent});
                startInsert(editor, state, command, {indent.size(), first});
                return true;
            }
            eraseRange(buffer, text, *range);
            startInsert(editor, state, command, range->begin);
            return true;
        }
        if (op == ">" || op == "<") {
            const auto first = range->begin.y();
            const auto last = range->linewise ? range->end.y() : range->end.y();
            shiftLines(buffer, first, last, op == ">", 1);
            const auto after = Text{buffer};
            setCursor(
                editor, state, {after.firstNonBlank(first), first}, false);
            return true;
        }
        if (op == "g~" || op == "gu" || op == "gU") {
            changeCase(buffer, *range, op, text);
            if (range->linewise) {
                setCursor(editor, state, {cursor.x(), range->begin.y()}, true);
            }
            else {
                setCursor(editor, state, range->begin, false);
            }
            return true;
        }
        return false; // = (reindent) is not there yet.
    }

    // Commands.
    const auto &c = command.command;
    auto runAs = [&](const char *keys) {
        auto parser = Parser{};
        auto parsed = Parsed{};
        for (auto *k = keys; *k; ++k) {
            if (parser.key(KeyEvent{Key::Text, *k}) == Parser::Status::Done) {
                parsed = parser.result();
            }
        }
        parsed.count = command.count;
        parsed.reg = command.reg;
        const auto repeating = state.isRepeating;
        state.isRepeating = true; // Recorded as the command itself
        const auto ok = run(env, parsed);
        state.isRepeating = repeating;
        return ok;
    };

    if (c == "<esc>") {
        return true;
    }
    if (c == "<cr>") {
        // A read-only view follows what is under the cursor (a commit, a
        // link); elsewhere it is +.
        if (editor.file() && editor.file()->isReadOnly()) {
            env->standardCommands().follow_or_down(env);
            return true;
        }
        auto plus = command;
        plus.command.clear();
        plus.motion = "+";
        return run(env, plus);
    }
    if (c == "/" || c == "?") {
        env->mainWindow().showVimSearch(c == "/" ? 1 : -1);
        return true;
    }
    if (c == "gd") {
        StandardCommands::get().f("goto_definition")(env);
        return true;
    }
    if (c == "x") {
        if (text.isEmpty(cursor.y())) {
            return false;
        }
        return runAs("dl");
    }
    if (c == "X") {
        return runAs("dh");
    }
    if (c == "D") {
        return runAs("d$");
    }
    if (c == "C") {
        if (text.isEmpty(cursor.y())) {
            startInsert(editor, state, command, cursor);
            return true;
        }
        return runAs("c$");
    }
    if (c == "s") {
        if (text.isEmpty(cursor.y())) {
            startInsert(editor, state, command, cursor);
            return true;
        }
        return runAs("cl");
    }
    if (c == "S") {
        return runAs("cc");
    }
    if (c == "Y") {
        return runAs("yy");
    }
    if (c == "i" || c == "a" || c == "I" || c == "A") {
        auto p = cursor;
        if (c == "a" && !text.isEmpty(cursor.y())) {
            p = Position{cursor.x() + 1, cursor.y()};
        }
        else if (c == "I") {
            p = Position{
                std::min(text.firstNonBlank(cursor.y()), text.len(cursor.y())),
                cursor.y()};
            if (!indentationOf(text, cursor.y()).empty() &&
                indentationOf(text, cursor.y()).size() ==
                    text.len(cursor.y())) {
                p = Position{text.len(cursor.y()), cursor.y()};
            }
        }
        else if (c == "A") {
            p = Position{text.len(cursor.y()), cursor.y()};
        }
        startInsert(editor, state, command, p);
        return true;
    }
    if (c == "o" || c == "O") {
        const auto indent = indentationOf(text, cursor.y());
        if (c == "o") {
            insert(at(buffer, {text.len(cursor.y()), cursor.y()}),
                   FString{"\n" + indent});
            startInsert(
                editor, state, command, {indent.size(), cursor.y() + 1});
        }
        else {
            insert(at(buffer, {0, cursor.y()}), FString{indent + "\n"});
            startInsert(editor, state, command, {indent.size(), cursor.y()});
        }
        return true;
    }
    if (c == "p" || c == "P" || c == "gp" || c == "gP") {
        const auto reg = loadRegister(*env, command.reg);
        if (reg.value.empty()) {
            return false;
        }
        auto value = std::string{};
        for (int i = 0; i < count; ++i) {
            value += reg.value;
        }
        const auto after = c == "p" || c == "gp";
        if (reg.isLine) {
            auto lines = value;
            if (!lines.empty() && lines.back() == '\n') {
                lines.pop_back();
            }
            size_t first = 0;
            if (after) {
                insert(at(buffer, {text.len(cursor.y()), cursor.y()}),
                       FString{"\n" + lines});
                first = cursor.y() + 1;
            }
            else {
                insert(at(buffer, {0, cursor.y()}), FString{lines + "\n"});
                first = cursor.y();
            }
            const auto now = Text{buffer};
            const auto added = static_cast<size_t>(
                std::count(lines.begin(), lines.end(), '\n'));
            if (c == "gp" || c == "gP") {
                setCursor(editor,
                          state,
                          {0, std::min(first + added + 1, now.lines() - 1)},
                          false);
            }
            else {
                setCursor(
                    editor, state, {now.firstNonBlank(first), first}, false);
            }
            return true;
        }
        auto p = cursor;
        if (after && !text.isEmpty(cursor.y())) {
            p = Position{cursor.x() + 1, cursor.y()};
        }
        const auto inserted = FString{value};
        const auto end = insert(at(buffer, p), inserted).pos();
        if (value.find('\n') != std::string::npos) {
            setCursor(editor, state, p, false); // At the start of it.
        }
        else if (c == "gp" || c == "gP") {
            setCursor(editor, state, end, false);
        }
        else {
            setCursor(
                editor, state, {end.x() > 0 ? end.x() - 1 : 0, end.y()}, false);
        }
        return true;
    }
    if (c == "J" || c == "gJ") {
        const auto joins = std::max(1, count - 1);
        if (cursor.y() + 1 >= text.lines()) {
            return false;
        }
        Position joinedAt = cursor;
        for (int i = 0; i < joins && cursor.y() + 1 < Text{buffer}.lines();
             ++i) {
            const auto t = Text{buffer};
            const auto y = cursor.y();
            const auto len = t.len(y);
            // The next line's indentation goes; a space joins them.
            size_t skip = 0;
            while (skip < t.len(y + 1) && (t.at({skip, y + 1}) == ' ' ||
                                           t.at({skip, y + 1}) == '\t')) {
                ++skip;
            }
            if (c == "gJ") {
                skip = 0;
            }
            auto joint = std::string{};
            const auto nextEmpty = skip >= t.len(y + 1);
            if (c == "J" && len > 0 && !nextEmpty &&
                t.at({len - 1, y}) != ' ' && t.at({skip, y + 1}) != ')') {
                joint = " ";
            }
            replace(
                CursorRange{at(buffer, {len, y}), at(buffer, {skip, y + 1})},
                FString{joint});
            joinedAt = Position{len > 0 && joint.empty() && !nextEmpty ? len
                                : len > 0 && joint.empty()             ? len - 1
                                                                       : len,
                                y};
            if (len == 0 && joint.empty()) {
                joinedAt = Position{0, y};
            }
        }
        setCursor(editor, state, joinedAt, false);
        return true;
    }
    if (c == "~") {
        if (text.isEmpty(cursor.y())) {
            return false;
        }
        const auto end = std::min(cursor.x() + count, text.len(cursor.y()));
        changeCase(buffer, Range{cursor, {end, cursor.y()}, false}, "g~", text);
        setCursor(editor, state, {end, cursor.y()}, false);
        return true;
    }
    if (c == "r") {
        const auto end = cursor.x() + count;
        if (end > text.len(cursor.y())) {
            return false;
        }
        auto replacement = FString{};
        for (int i = 0; i < count; ++i) {
            replacement += FString{toUtf8(command.argument)};
        }
        replace(CursorRange{at(buffer, cursor), at(buffer, {end, cursor.y()})},
                replacement);
        setCursor(editor, state, {end - 1, cursor.y()}, false);
        return true;
    }
    if (c == "u") {
        for (int i = 0; i < count; ++i) {
            const auto start = lastChangeStart(buffer);
            if (!start) {
                break;
            }
            if (editor.undoMajor() == UndoResult::Conflict) {
                env->statusMessage(FString{"can't undo: someone changed this "
                                           "text since",
                                           Palette::error});
                break;
            }
            auto before = std::optional<Position>{};
            if (!state.undoCursors.empty()) {
                before = state.undoCursors.back();
                state.undoCursors.pop_back();
            }
            auto p = *start;
            if (p.x() == std::numeric_limits<size_t>::max()) {
                // A line put back: at most its first non-blank, and not
                // after where the cursor was before the change.
                const auto first = Text{buffer}.firstNonBlank(p.y());
                p = Position{before ? std::min(before->x(), first) : first,
                             p.y()};
            }
            setCursor(editor, state, p, false);
        }
        return true;
    }
    if (c == "<C-r>" || c == "U") {
        for (int i = 0; i < count; ++i) {
            if (buffer.history().redoMajor() == UndoResult::Conflict) {
                env->statusMessage(FString{"can't redo: someone changed this "
                                           "text since",
                                           Palette::error});
                break;
            }
        }
        if (auto start = lastChangeStart(buffer)) {
            setCursor(editor, state, *start, false);
        }
        return true;
    }
    if (c == ".") {
        if (state.lastChange.command.empty() && state.lastChange.op.empty()) {
            return false;
        }
        auto again = state.lastChange;
        if (command.count) {
            again.count = command.count;
        }
        const auto insertKeys = state.lastInsert;
        state.isRepeating = true;
        const auto ok = run(env, again);
        if (ok && startsInsert(again)) {
            // The text typed in its insert, then back to normal mode.
            for (auto &key : insertKeys) {
                typeInInsert(editor, key);
            }
            state.insertKeys = insertKeys; // For a count: once more each
            finishInsert(editor);
        }
        state.isRepeating = false;
        return ok;
    }
    if (c == "v" || c == "V" || c == "<C-q>") {
        editor.mode(createVimVisualMode(c == "V"));
        return true;
    }
    if (c == "m") {
        state.marks[command.argument] = cursor;
        return true;
    }
    return false;
}

void shiftSelection(Editor &editor, bool right) {
    auto anchor = editor.selectionAnchor();
    if (!anchor) {
        return;
    }
    auto &buffer = editor.buffer();
    auto cursor = editor.cursor().pos();
    auto from = anchor->pos();
    const auto first = std::min(from.y(), cursor.y());
    const auto last = std::max(from.y(), cursor.y());
    // The selection keeps its characters: its ends move with the text.
    auto lengths = std::vector<size_t>{};
    for (auto y = first; y <= last; ++y) {
        lengths.push_back(buffer.lineAt(y).size());
    }
    shiftLines(buffer, first, last, right, 1, indentUnit(editor));
    auto moved = [&](Position p) {
        const auto before = lengths.at(p.y() - first);
        const auto after = buffer.lineAt(p.y()).size();
        const auto x = after >= before          ? p.x() + (after - before)
                       : p.x() > before - after ? p.x() - (before - after)
                                                : 0;
        return Position{x, p.y()};
    };
    editor.selectionAnchor(Cursor{buffer, moved(from)});
    editor.cursor(Cursor{buffer, moved(cursor)}, false);
    buffer.history().markMajor();
}

bool runVisual(std::shared_ptr<IEnvironment> env,
               const Parsed &command,
               bool linewise) {
    auto &editor = env->editor();
    auto &buffer = editor.buffer();
    auto &state = editor.vimState();
    const auto text = Text{buffer};
    const auto cursor = editor.cursor().pos();
    updateWantedColumn(state, cursor);
    const auto count = countOr(command, 1);
    const auto anchor =
        editor.selectionAnchor() ? editor.selectionAnchor()->pos() : cursor;

    // A motion moves the cursor; the anchor stays.
    if (command.op.empty() && command.command.empty() && !command.isObject) {
        // As for an operator: the cursor may go onto the newline (l, w).
        auto target = motionTarget(editor, state, command, cursor, true);
        if (!target) {
            return false;
        }
        const auto vertical = command.motion == "j" || command.motion == "k" ||
                              command.motion == "gj" || command.motion == "gk";
        auto p =
            Position{std::min(target->x(), text.len(target->y())), target->y()};
        if (vertical) {
            p = Position{state.wantsEnd ? text.len(target->y())
                                        : std::min(state.wantedColumn,
                                                   text.len(target->y())),
                         target->y()};
        }
        // $ goes onto the newline in visual mode (it is selected).
        if (command.motion == "$") {
            p = Position{text.len(target->y()), target->y()};
        }
        editor.cursor(at(buffer, p));
        if (!vertical) {
            state.wantedColumn = p.x();
            state.wantsEnd = command.motion == "$";
        }
        state.wantedAt = p;
        return true;
    }
    if (command.isObject) {
        auto object = textObject(text, cursor, command);
        if (!object) {
            return false;
        }
        if (object->linewise) {
            editor.selectionAnchor(at(buffer, {0, object->begin.y()}));
            editor.cursor(at(buffer, {0, object->end.y()}));
            return true;
        }
        if (object->end == object->begin) {
            return false;
        }
        editor.selectionAnchor(at(buffer, object->begin));
        auto last = text.prev(object->end).value_or(object->end);
        editor.cursor(at(buffer, last));
        return true;
    }

    // The selection as a range.
    auto begin = anchor;
    auto end = cursor;
    if (end.y() < begin.y() || (end.y() == begin.y() && end.x() < begin.x())) {
        std::swap(begin, end);
    }
    const auto &c = command.command;
    // These act on whole lines also in v.
    const auto lines = linewise || c == "X" || c == "D" || c == "Y" ||
                       c == "C" || c == "S" || c == "R";
    auto range = Range{};
    if (lines) {
        range = Range{{0, begin.y()}, {0, end.y()}, true};
    }
    else {
        auto last = Position{end.x() + 1, end.y()};
        if (end.x() >= text.len(end.y())) {
            // The newline is selected ($): the next line joins.
            last = end.y() + 1 < text.lines()
                       ? Position{0, end.y() + 1}
                       : Position{text.len(end.y()), end.y()};
        }
        range = Range{begin, last, false};
    }

    auto toNormal = [&](Position p, bool firstNonBlank) {
        editor.clearSelection();
        editor.mode(createVimNormalMode());
        const auto now = Text{buffer};
        auto y = std::min(p.y(), now.lines() - 1);
        auto x = firstNonBlank ? now.firstNonBlank(y) : p.x();
        setCursor(editor, state, {x, y}, false);
    };

    if (c == "<esc>" || (c == "v" && !linewise) || (c == "V" && linewise)) {
        editor.clearSelection();
        editor.mode(createVimNormalMode());
        setCursor(editor, state, cursor, false);
        return true;
    }
    if (c == "v" || c == "V") {
        editor.mode(createVimVisualMode(c == "V"));
        editor.selectionAnchor(at(buffer, anchor));
        editor.cursor(at(buffer, cursor));
        return true;
    }
    if (c == "/" || c == "?") {
        // The cursor moves to the match; the selection goes along.
        env->mainWindow().showVimSearch(c == "/" ? 1 : -1);
        return true;
    }
    if (c == "o" || c == "O") {
        editor.selectionAnchor(at(buffer, cursor));
        editor.cursor(at(buffer, anchor));
        return true;
    }
    const auto content = rangeText(buffer, text, range);
    if (c == "y" || c == "Y") {
        storeRegister(*env, command.reg, content, range.linewise, true);
        toNormal(lines ? Position{begin.x(), begin.y()} : begin, false);
        return true;
    }
    if (c == "d" || c == "x" || c == "X" || c == "D") {
        storeRegister(*env, command.reg, content, range.linewise, false);
        eraseRange(buffer, text, range);
        toNormal(range.begin, range.linewise);
        return true;
    }
    if (c == "c" || c == "s" || c == "C" || c == "S" || c == "R") {
        storeRegister(*env, command.reg, content, range.linewise, false);
        editor.clearSelection();
        if (range.linewise) {
            const auto indent = indentationOf(text, range.begin.y());
            replace(CursorRange{at(buffer, {0, range.begin.y()}),
                                at(buffer,
                                   {text.len(range.end.y()), range.end.y()})},
                    FString{indent});
            startInsert(
                editor, state, command, {indent.size(), range.begin.y()});
            return true;
        }
        eraseRange(buffer, text, range);
        startInsert(editor, state, command, range.begin);
        return true;
    }
    if (c == ">" || c == "<") {
        shiftLines(buffer, begin.y(), end.y(), c == ">", count);
        toNormal({0, begin.y()}, true);
        return true;
    }
    if (c == "~" || c == "u" || c == "U" || c == "g~" || c == "gu" ||
        c == "gU") {
        const auto op = c == "u" || c == "gu"   ? "gu"
                        : c == "U" || c == "gU" ? "gU"
                                                : "g~";
        changeCase(buffer, range, op, text);
        toNormal(range.linewise ? Position{begin.x(), begin.y()} : begin,
                 false);
        return true;
    }
    if (c == "J" || c == "gJ") {
        editor.clearSelection();
        editor.mode(createVimNormalMode());
        setCursor(editor, state, {0, begin.y()}, false);
        auto join = command;
        join.command = c;
        join.count =
            static_cast<int>(std::max<size_t>(end.y() - begin.y() + 1, 2));
        return run(env, join);
    }
    if (c == "r") {
        auto [from, to] = charRange(text, range);
        auto replaced = FString{};
        for (auto p = std::optional<Position>{from}; p && *p != to;
             p = text.next(*p)) {
            replaced += text.at(*p) == '\n' ? FString{"\n"}
                                            : FString{toUtf8(command.argument)};
        }
        replace(CursorRange{at(buffer, from), at(buffer, to)}, replaced);
        toNormal(range.linewise ? Position{0, begin.y()} : begin, false);
        return true;
    }
    if (c == "p" || c == "P") {
        const auto reg = loadRegister(*env, command.reg);
        storeRegister(*env, 0, content, range.linewise, false);
        eraseRange(buffer, text, range);
        auto value = reg.value;
        if (reg.isLine && !range.linewise) {
            value = "\n" + value;
        }
        else if (!reg.isLine && range.linewise) {
            value += "\n";
        }
        const auto endOf =
            insert(at(buffer, range.begin), FString{value}).pos();
        toNormal({endOf.x() > 0 ? endOf.x() - 1 : 0, endOf.y()}, false);
        return true;
    }
    if (c == "I" || c == "A") {
        editor.clearSelection();
        auto p = c == "I" ? begin
                          : Position{std::min(end.x() + 1, text.len(end.y())),
                                     end.y()};
        if (lines) {
            p = c == "I" ? Position{text.firstNonBlank(begin.y()), begin.y()}
                         : Position{text.len(end.y()), end.y()};
        }
        startInsert(editor, state, command, p);
        return true;
    }
    return false;
}

} // namespace vim
