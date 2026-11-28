#include "files/file.h"
#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorrange.h"
#include "views/editor.h"
#include <limits>
#include <map>
#include <memory>
#include <string>

namespace selection_draw_test {

/// A buffer for `path`, which decides whether lines wrap (text files do).
std::shared_ptr<Buffer> buffer(const std::string &text, const char *path) {
    auto ret = std::make_shared<Buffer>();
    ret->assignFile(std::make_unique<File>(path)); // Not on disk: empty.
    ret->replaceText(text);
    return ret;
}

struct Row {
    size_t x = 0;
    std::string text;
    std::string marks; // '#' where selected, '.' elsewhere.
};

/// The rows drawn by the selection overlay, after a normal draw.
std::map<size_t, Row> drawSelection(Editor &editor,
                                    Position from,
                                    Position to,
                                    size_t *textX = nullptr) {
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    auto mainX = size_t{0};
    screen.mock_draw_3.onCall(
        [&](size_t x, size_t, FStringView) { mainX = std::max(mainX, x); });
    screen.mock_title_1.nice();
    editor.draw(screen);
    // Only the text is drawn at the text's column.
    if (textX) {
        *textX = mainX;
    }

    auto rows = std::map<size_t, Row>{};
    auto overlay = MockScreen{};
    overlay.mock_draw_3.nice();
    overlay.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        auto row = Row{x, static_cast<std::string>(FString{text}), ""};
        for (auto &c : text) {
            row.marks += c.f == Palette::selection ? '#' : '.';
        }
        rows[y] = row;
    });
    auto &buffer = editor.buffer();
    editor.bufferView().drawSpecial(
        overlay,
        CursorRange{Cursor{buffer, from.x(), from.y()},
                    Cursor{buffer, to.x(), to.y()}},
        Palette::selection);
    return rows;
}

} // namespace selection_draw_test

TEST_SUIT_BEGIN(SelectionDraw)

TEST_CASE("the selection is shown on every wrapped row of a line") {
    using namespace selection_draw_test;
    // 25 characters, wrapped at the 10 columns of text.
    auto b = buffer("abcdefghijklmnopqrstuvwxy\nnext\n", "/tmp/sel.txt");
    auto editor = Editor{nullptr, b};
    editor.showLines(true);
    editor.width(14); // Four columns of line numbers, ten of text.
    editor.height(6);

    auto rows = drawSelection(editor, {5, 0}, {22, 0});
    ASSERT_EQ(rows.size(), 3u);
    ASSERT_EQ(rows.at(0).text, "abcdefghij");
    ASSERT_EQ(rows.at(0).marks, ".....#####");
    ASSERT_EQ(rows.at(1).text, "klmnopqrst");
    ASSERT_EQ(rows.at(1).marks, "##########");
    ASSERT_EQ(rows.at(2).text, "uvwxy");
    ASSERT_EQ(rows.at(2).marks, "##..."); // The end is not included.
}

TEST_CASE("the newline is selected after the last wrapped row only") {
    using namespace selection_draw_test;
    auto b = buffer("abcdefghijklmnopqrstuvwxy\nnext\n", "/tmp/sel.txt");
    auto editor = Editor{nullptr, b};
    editor.showLines(true);
    editor.width(14); // Four columns of line numbers, ten of text.
    editor.height(6);

    auto rows = drawSelection(editor, {12, 0}, {2, 1});
    ASSERT_EQ(rows.size(), 3u); // Not the first row.
    ASSERT_EQ(rows.at(1).marks, "..########");
    ASSERT_EQ(rows.at(2).text, "uvwxy ");
    ASSERT_EQ(rows.at(2).marks, "######");
    ASSERT_EQ(rows.at(3).text, "next");
    ASSERT_EQ(rows.at(3).marks, "##..");

    // From the end of a line: only its newline.
    rows = drawSelection(editor, {25, 0}, {1, 1});
    ASSERT_EQ(rows.at(2).marks, ".....#");
}

TEST_CASE("the selection follows horizontal scrolling and is clipped") {
    using namespace selection_draw_test;
    // Code does not wrap.
    auto b = buffer("abcdefghijklmnopqrstuvwxy\n", "/tmp/sel.cpp");
    auto editor = Editor{nullptr, b};
    editor.showLines(true);
    editor.width(14); // Four columns of line numbers, ten of text.
    editor.height(3);
    editor.bufferView().scroll(10, 0);

    auto textX = size_t{};
    auto rows = drawSelection(editor, {12, 0}, {15, 0}, &textX);
    ASSERT_EQ(rows.size(), 1u);
    // The same columns as the text: "klmnopqrst" from the scroll.
    ASSERT_EQ(rows.at(0).text, "klmnopqrst");
    ASSERT_EQ(rows.at(0).marks, "..###.....");

    // Selected beyond the right edge: not drawn past the text's width.
    rows = drawSelection(editor, {18, 0}, {25, 0});
    ASSERT_EQ(rows.at(0).text, "klmnopqrst");
    ASSERT_EQ(rows.at(0).marks, "........##");

    // Scrolled out of view to the left: nothing shown as selected.
    rows = drawSelection(editor, {2, 0}, {5, 0});
    EXPECT_TRUE(rows.empty() ||
                rows.at(0).marks.find('#') == std::string::npos);
}

TEST_CASE("double-width characters keep the selection on the right text") {
    using namespace selection_draw_test;
    auto b = buffer("aあいb\nc\n", "/tmp/sel.txt");
    auto editor = Editor{nullptr, b};
    editor.showLines(true);
    editor.width(20);
    editor.height(3);

    // The whole piece is drawn from the line's start, so the screen lays out
    // the wide characters as in the text.
    auto rows = drawSelection(editor, {2, 0}, {1, 1});
    ASSERT_EQ(rows.at(0).text, "aあいb ");
    ASSERT_EQ(rows.at(0).marks, "..###");
    ASSERT_EQ(rows.at(1).marks, "#");
}

TEST_CASE("wrapped rows keep all their text when the line numbers widen") {
    using namespace selection_draw_test;
    // Over 100 lines: five columns of line numbers instead of four.
    auto text = std::string{"abcdefghijklmnopqrstuvwxy\n"};
    for (int i = 0; i < 150; ++i) {
        text += "x\n";
    }
    auto b = buffer(text, "/tmp/sel.txt");
    auto editor = Editor{nullptr, b};
    editor.showLines(true);
    editor.width(15);
    editor.height(4);

    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    auto rows = std::map<size_t, std::pair<size_t, std::string>>{};
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        auto str = static_cast<std::string>(FString{text});
        if (x == editor.bufferView().numberWidth() &&
            str.find_first_not_of(' ') != std::string::npos) {
            rows[y] = {x, str};
        }
    });
    editor.draw(screen);
    ASSERT_EQ(editor.bufferView().numberWidth(), 5u);
    ASSERT_EQ(rows.at(0).second, "abcdefghij");
    ASSERT_EQ(rows.at(1).second, "klmnopqrst");
    ASSERT_EQ(rows.at(2).second, "uvwxy");
}

TEST_SUIT_END

TEST_SUIT_BEGIN(LineNumberGutter)

TEST_CASE("an editor without line numbers has no gutter") {
    using namespace selection_draw_test;
    auto b = buffer("abc\n", "/tmp/sel.txt");
    auto editor = Editor{nullptr, b};
    editor.showLines(false);
    editor.width(14);
    editor.height(2);
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    auto firstX = std::numeric_limits<size_t>::max();
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        if (y == 0 && FString{text}.size() && FString{text}.front().c == 'a') {
            firstX = std::min(firstX, x);
        }
    });
    editor.draw(screen);
    EXPECT_EQ(firstX, 0u);
    EXPECT_EQ(editor.bufferView().cursorToScreen({3, 0}).x(), 3u);
}

TEST_SUIT_END
