
#include "markdowntools.h"
#include "script/ienvironment.h"
#include "text/cursorops.h"
#include "text/cursorrange.h"
#include "text/cursorrangeops.h"
#include "views/editor.h"
#include <memory>

namespace {

/// Toggles "- [ ]" and "- [x]" on the cursor's line (also "*" and "+"
/// lists, indented). A list item without a box gets one, any other line
/// becomes an unchecked item.
void toggleCheckMark(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();
    auto &buffer = editor.buffer();
    const auto cursor = editor.cursor();
    const auto y = cursor.y();
    const auto line = FString{buffer.lineAt(y)};
    auto at = [&](size_t x) -> char {
        if (x >= line.size()) {
            return 0;
        }
        const auto c = line.at(x).c;
        return c.size() == 1 ? c.front() : 0;
    };

    auto start = size_t{0};
    while (at(start) == ' ' || at(start) == '\t') {
        ++start;
    }
    const auto isMarker =
        (at(start) == '-' || at(start) == '*' || at(start) == '+') &&
        at(start + 1) == ' ';
    if (isMarker && at(start + 2) == '[' && at(start + 4) == ']') {
        const auto box = start + 3;
        replace(CursorRange{Cursor{buffer, box, y}, Cursor{buffer, box + 1, y}},
                at(box) == ' ' ? "x" : " ");
        return;
    }

    // No box yet: one where the text starts.
    const auto x = isMarker ? start + 2 : start;
    const auto text = FString{isMarker ? "[ ] " : "- [ ] "};
    insert(Cursor{buffer, x, y}, text);
    if (cursor.x() >= x) {
        editor.cursor(Cursor{buffer, cursor.x() + text.size(), y});
    }
}

} // namespace

void registerMarkdownTools(StandardCommands &sc) {
    sc.addCommand("toggle_checkmark", toggleCheckMark, nullptr);
}
