#include "syntax/matsprakhighlighting.h"
#include "core/profiler.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorrangeops.h"
#include <algorithm>
#include <array>
#include <string_view>

namespace {

// The token classes of matsprak's own editor support
// (editors/vscode/syntaxes/matsprak.tmLanguage.json in matsprak).
constexpr auto keywords = std::to_array<std::string_view>({
    "as",        "break", "const", "continue", "else",   "enum",   "extern",
    "fn",        "for",   "if",    "impl",     "import", "in",     "inout",
    "interface", "ir",    "let",   "loop",     "match",  "module", "mut",
    "operator",  "out",   "pub",   "pure",     "return", "struct", "test",
    "unsafe",    "use",   "var",   "while",
});

constexpr auto atoms =
    std::to_array<std::string_view>({"true", "false", "null", "this"});

constexpr auto primitives = std::to_array<std::string_view>({
    "i8",
    "i16",
    "i32",
    "i64",
    "isize",
    "u8",
    "u16",
    "u32",
    "u64",
    "usize",
    "f32",
    "f64",
    "bool",
    "void",
});

template <typename List>
bool contains(const List &list, std::string_view word) {
    return std::find(list.begin(), list.end(), word) != list.end();
}

bool isLetter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

bool isWordCharacter(char c) {
    return isLetter(c) || isDigit(c);
}

class Tokenizer {
public:
    explicit Tokenizer(const std::vector<std::string> &lines)
        : _lines{lines} {}

    std::vector<MatsprakToken> run() {
        for (_y = 0; _y < _lines.size(); ++_y) {
            line(_lines[_y]);
        }
        return std::move(_tokens);
    }

private:
    void add(size_t begin, size_t end, FormatType format) {
        if (end > begin) {
            _tokens.push_back({_y, begin, end, format});
        }
    }

    /// Inside a block comment from `x`: where it ends on this line, or npos
    size_t blockComment(const std::string &text, size_t x) {
        while (x < text.size()) {
            if (text.compare(x, 2, "/*") == 0) {
                ++_commentDepth;
                x += 2;
            }
            else if (text.compare(x, 2, "*/") == 0) {
                x += 2;
                if (--_commentDepth == 0) {
                    return x;
                }
            }
            else {
                ++x;
            }
        }
        return std::string::npos;
    }

    /// The end of a string or character literal opened at `x`
    static size_t quoted(const std::string &text, size_t x) {
        const auto quote = text[x];
        for (++x; x < text.size(); ++x) {
            if (text[x] == '\\') {
                ++x;
            }
            else if (text[x] == quote) {
                return x + 1;
            }
        }
        return text.size();
    }

    void line(const std::string &text) {
        auto x = size_t{0};
        if (_commentDepth > 0) {
            const auto end = blockComment(text, 0);
            add(0, std::min(end, text.size()), Palette::comment);
            if (end == std::string::npos) {
                return;
            }
            x = end;
        }
        while (x < text.size()) {
            const auto c = text[x];
            if (text.compare(x, 2, "//") == 0) {
                add(x, text.size(), Palette::comment);
                return;
            }
            if (text.compare(x, 2, "/*") == 0) {
                _commentDepth = 1;
                const auto end = blockComment(text, x + 2);
                add(x, std::min(end, text.size()), Palette::comment);
                if (end == std::string::npos) {
                    return;
                }
                x = end;
                continue;
            }
            if (c == '"') {
                const auto end = quoted(text, x);
                add(x, end, Palette::string);
                x = end;
                continue;
            }
            // A character ('a', '\n'); a lone ' is a digit separator or
            // something else, left as it is.
            if (c == '\'') {
                const auto end = quoted(text, x);
                if (end <= text.size() && end > x + 2 &&
                    text[end - 1] == '\'' && end - x <= 12) {
                    add(x, end, Palette::string);
                    x = end;
                    continue;
                }
                ++x;
                continue;
            }
            if (isDigit(c)) {
                auto end = x + 1;
                while (end < text.size() &&
                       (isWordCharacter(text[end]) || text[end] == '\'' ||
                        (text[end] == '.' && end + 1 < text.size() &&
                         isDigit(text[end + 1])) ||
                        ((text[end] == '+' || text[end] == '-') &&
                         (text[end - 1] == 'e' || text[end - 1] == 'E') &&
                         text.compare(x, 2, "0x") != 0))) {
                    ++end;
                }
                add(x, end, Palette::constant);
                x = end;
                continue;
            }
            if (isLetter(c)) {
                auto end = x + 1;
                while (end < text.size() && isWordCharacter(text[end])) {
                    ++end;
                }
                word(text, x, end);
                x = end;
                continue;
            }
            ++x;
        }
    }

    void word(const std::string &text, size_t begin, size_t end) {
        const auto word = std::string_view{text}.substr(begin, end - begin);
        if (contains(keywords, word)) {
            add(begin, end, Palette::statement);
            return;
        }
        if (contains(atoms, word)) {
            add(begin, end, Palette::constant);
            return;
        }
        if (contains(primitives, word) || (word[0] >= 'A' && word[0] <= 'Z')) {
            add(begin, end, Palette::type);
            return;
        }
        // A call or a function's name: the next character that is not a
        // space is `(` (generic arguments in between are not looked through)
        auto next = end;
        while (next < text.size() && text[next] == ' ') {
            ++next;
        }
        if (next < text.size() && text[next] == '(') {
            add(begin, end, Palette::identifier);
        }
    }

    const std::vector<std::string> &_lines;
    std::vector<MatsprakToken> _tokens;
    size_t _y = 0;
    int _commentDepth = 0;
};

} // namespace

std::vector<MatsprakToken> matsprakTokens(
    const std::vector<std::string> &lines) {
    return Tokenizer{lines}.run();
}

bool MatsprakHighlighting::shouldEnable(const std::filesystem::path &path) {
    return path.extension() == ".msp";
}

bool MatsprakHighlighting::highlightStatic(Buffer &buffer) {
    auto duration = ProfileDuration{};
    auto lines = std::vector<std::string>{};
    lines.reserve(buffer.lines().size());
    for (auto &line : buffer.lines()) {
        auto text = std::string{};
        text.reserve(line.size());
        for (auto &c : line) {
            text.push_back(c.c.front());
        }
        lines.push_back(std::move(text));
    }
    format(all(buffer), Palette::standard);
    for (auto &token : matsprakTokens(lines)) {
        format(CursorRange{buffer,
                           {token.begin, token.line},
                           {token.end, token.line}},
               token.format);
    }
    buffer.isColorsOld(false);
    buffer.emitChangeSignal();
    return true;
}

bool MatsprakHighlighting::highlight(Buffer &buffer) {
    if (!shouldEnable(buffer.path())) {
        return false;
    }
    return highlightStatic(buffer);
}
