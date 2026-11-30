#include "screenframe.h"
#include "core/archive.h"
#include "screen/iscreen.h"
#include "text/utf8char.h"

namespace {

constexpr auto replacement = std::string_view{"\xef\xbf\xbd"}; // U+FFFD

/// The cell as UTF-8: NUL for an empty cell, U+FFFD when it is not a whole
/// UTF-8 character (the message is JSON, which only takes valid UTF-8)
void appendCell(std::string &text, const Utf8Char &c) {
    if (c.at(0) == '\0') {
        text.push_back('\0');
        return;
    }
    auto expected = utf8size(c.at(0));
    if (expected == 0 || c.size() != expected) {
        text += replacement;
        return;
    }
    for (size_t i = 1; i < expected; ++i) {
        if ((c.at(i) & 0b11000000) != 0b10000000) {
            text += replacement;
            return;
        }
    }
    for (size_t i = 0; i < expected; ++i) {
        text.push_back(c.at(i));
    }
}

} // namespace

ScreenFrame::Row::Row(size_t x, size_t y, FStringView str)
    : x{x}
    , y{y} {
    text.reserve(str.size());
    for (size_t i = 0; i < str.size(); ++i) {
        auto &cell = str.at(i);
        appendCell(text, cell.c);
        auto f = static_cast<long long>(cell.f);
        if (!styles.empty() && styles.back().at(2) == f) {
            ++styles.back().at(1);
        }
        else {
            styles.push_back({static_cast<long long>(i), 1, f});
        }
    }
}

FString ScreenFrame::Row::cells() const {
    auto str = FString{};
    str.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        auto size = text.at(i) == '\0' ? 1 : utf8size(text.at(i));
        if (size == 0 || i + size > text.size()) {
            str.emplace_back(Utf8Char{replacement});
            ++i;
            continue;
        }
        str.emplace_back(Utf8Char{std::string_view{text}.substr(i, size)});
        i += size;
    }

    for (auto &run : styles) {
        if (run.size() != 3 || run.at(0) < 0 || run.at(1) < 0) {
            continue;
        }
        auto begin = static_cast<size_t>(run.at(0));
        auto end = std::min(begin + static_cast<size_t>(run.at(1)), str.size());
        for (auto i = begin; i < end; ++i) {
            str.at(i).f = static_cast<FormatType>(run.at(2));
        }
    }
    return str;
}

void ScreenFrame::Row::visit(Archive &arch) {
    arch("x", x);
    arch("y", y);
    arch("text", text);
    arch("styles", styles);
}

void ScreenFrame::apply(IScreen &screen) const {
    if (clear) {
        screen.clear();
    }
    for (auto &row : rows) {
        screen.draw(row.x, row.y, row.cells());
    }
    if (cursorStyle) {
        screen.cursorStyle(*cursorStyle);
    }
    if (title) {
        screen.title(*title);
    }
    screen.cursor(cursorX, cursorY);
    screen.refresh();
}

void ScreenFrame::visit(Archive &arch) {
    if (arch.direction == Archive::Out) {
        if (clear) {
            arch.set("clear", 1);
        }
        if (cursorStyle) {
            arch.set("cursorStyle", *cursorStyle);
        }
        if (title) {
            arch.set("title", *title);
        }
    }
    else {
        long long c = 0;
        arch("clear", c);
        clear = c != 0;
        auto style = CursorStyle{};
        if (arch("cursorStyle", style)) {
            cursorStyle = style;
        }
        auto t = std::string{};
        if (arch("title", t)) {
            title = std::move(t);
        }
    }
    arch("rows", rows);
    arch("cursorX", cursorX);
    arch("cursorY", cursorY);
}
