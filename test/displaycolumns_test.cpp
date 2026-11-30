#include "files/file.h"
#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/displaycolumns.h"
#include "views/editor.h"
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace display_columns_test {

std::string visible(const char *text, size_t from, size_t width) {
    return static_cast<std::string>(visibleColumns(FString{text}, from, width));
}

/// An editor on `text` in a file whose type wraps (.txt) or not (.cpp).
struct View {
    std::shared_ptr<Buffer> buffer = std::make_shared<Buffer>();
    Editor editor;

    View(const std::string &text, const char *path, size_t textColumns)
        : editor{nullptr, buffer} {
        buffer->assignFile(std::make_unique<File>(path)); // Not on disk.
        buffer->replaceText(text);
        editor.showLines(true);
        // Four columns of line numbers in these short files.
        editor.width(4 + textColumns);
        editor.height(5);
    }

    /// The text drawn on each row, after the line numbers.
    /// `viewOnly` draws the buffer view alone, without the editor scrolling
    /// to the cursor first.
    std::map<size_t, std::string> rows(bool viewOnly = false) {
        auto screen = MockScreen{};
        screen.mock_draw_3.nice();
        auto ret = std::map<size_t, std::string>{};
        screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
            if (x == 4) {
                ret[y] = static_cast<std::string>(FString{text});
            }
        });
        if (viewOnly) {
            editor.bufferView().draw(screen);
        }
        else {
            editor.draw(screen);
        }
        return ret;
    }

    Position screen(Position cursor) {
        return editor.bufferView().cursorToScreen(cursor);
    }
};

} // namespace display_columns_test

TEST_SUIT_BEGIN(DisplayColumns)

TEST_CASE("characters take zero, one or two columns") {
    EXPECT_EQ(charColumns(Utf8Char{"a"}), 1u);
    EXPECT_EQ(charColumns(Utf8Char{"ö"}), 1u);
    EXPECT_EQ(charColumns(Utf8Char{"─"}), 1u);
    EXPECT_EQ(charColumns(Utf8Char{"あ"}), 2u);
    EXPECT_EQ(charColumns(Utf8Char{"漢"}), 2u);
    EXPECT_EQ(charColumns(Utf8Char{"한"}), 2u);
    EXPECT_EQ(charColumns(Utf8Char{"Ａ"}), 2u); // Fullwidth.
    EXPECT_EQ(charColumns(Utf8Char{"😀"}), 2u);
    EXPECT_EQ(charColumns(Utf8Char{"́"}), 0u); // Combining acute.
    EXPECT_EQ(codePoint(Utf8Char{"😀"}), 0x1F600u);
    // A tab reaches the next tab stop.
    EXPECT_EQ(advance(Utf8Char{'\t'}, 0), 4u);
    EXPECT_EQ(advance(Utf8Char{'\t'}, 3), 1u);
    EXPECT_EQ(advance(Utf8Char{'\t'}, 4), 4u);
}

TEST_CASE("indices and columns convert both ways") {
    const auto text = FString{"aあ\tb"}; // a=0, あ=1-2, tab=3, b=4
    EXPECT_EQ(columnOf(text, 0), 0u);
    EXPECT_EQ(columnOf(text, 1), 1u);
    EXPECT_EQ(columnOf(text, 2), 3u);
    EXPECT_EQ(columnOf(text, 3), 4u);
    EXPECT_EQ(columnOf(text, 4), 5u); // After the text.
    EXPECT_EQ(textColumns(text), 5u);
    EXPECT_EQ(indexAtColumn(text, 0), 0u);
    EXPECT_EQ(indexAtColumn(text, 1), 1u);
    EXPECT_EQ(indexAtColumn(text, 2), 1u); // The second half of あ.
    EXPECT_EQ(indexAtColumn(text, 3), 2u);
    EXPECT_EQ(indexAtColumn(text, 4), 3u);
    EXPECT_EQ(indexAtColumn(text, 6), 5u); // Past the end.
}

TEST_CASE("the visible part expands tabs and blanks cut wide characters") {
    using display_columns_test::visible;
    EXPECT_EQ(visible("a\tb", 0, 10), "a   b");
    EXPECT_EQ(visible("あいう", 0, 6), "あいう");
    EXPECT_EQ(visible("あいう", 1, 4), " い "); // Cut on both sides.
    EXPECT_EQ(visible("あいう", 2, 2), "い");
    EXPECT_EQ(visible("abc", 5, 3), "");
    EXPECT_EQ(visible("éx", 0, 5), "éx"); // The mark stays on e.
    // Formats are kept, also on the spaces of a tab.
    auto text = FString{"\tx", 7};
    auto shown = visibleColumns(text, 0, 10);
    EXPECT_EQ(shown.size(), 5u);
    EXPECT_EQ(shown.at(0).f, 7);
}

TEST_CASE("lines with wide characters wrap by columns, keeping all text") {
    // 15 wide characters: 30 columns, wrapped at 10.
    auto view = display_columns_test::View{
        "あいうえおかきくけこさしすせそ\nend\n", "/tmp/columns.txt", 10};
    auto rows = view.rows();
    EXPECT_EQ(rows.at(0), "あいうえお");
    EXPECT_EQ(rows.at(1), "かきくけこ");
    EXPECT_EQ(rows.at(2), "さしすせそ");
    EXPECT_EQ(rows.at(3), "end");

    // An odd column count: a wide character that does not fit moves on.
    auto odd = display_columns_test::View{"aあいうえお\n", "/tmp/c.txt", 10};
    rows = odd.rows();
    EXPECT_EQ(rows.at(0), "aあいうえ");
    EXPECT_EQ(rows.at(1), "お");
}

TEST_CASE("long lines wrap at the column limit, or at the edge without one") {
    auto view =
        display_columns_test::View{"abcdefghijklmnop\n", "/tmp/c.txt", 12};
    view.editor.bufferView().columnLimit(5);
    auto rows = view.rows();
    EXPECT_EQ(rows.at(0), "abcde");
    EXPECT_EQ(rows.at(1), "fghij");

    view.editor.bufferView().columnLimit(0);
    rows = view.rows();
    EXPECT_EQ(rows.at(0), "abcdefghijkl");
    EXPECT_EQ(rows.at(1), "mnop");
}

TEST_CASE("the text area is shaded after the column limit") {
    auto view = display_columns_test::View{"ab\n", "/tmp/c.txt", 12};
    auto shadedFrom = [&] {
        auto screen = MockScreen{};
        screen.mock_draw_3.nice();
        auto from = size_t{0};
        screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
            if (y == 0 && !text.empty() && text.front().f == Palette::outside &&
                text.front().c == ' ') {
                from = x - 4;
            }
        });
        view.editor.bufferView().draw(screen);
        return from;
    };
    view.editor.bufferView().columnLimit(8);
    EXPECT_EQ(shadedFrom(), 8u);
    view.editor.bufferView().columnLimit(0);
    EXPECT_EQ(shadedFrom(), 0u); // None
}

TEST_CASE("past the document's end the text's background goes on down") {
    auto view = display_columns_test::View{"ab\n", "/tmp/c.txt", 20};
    view.editor.bufferView().columnLimit(8);
    auto formats = std::map<std::pair<size_t, size_t>, FormatType>{};
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        for (size_t i = 0; i < text.size(); ++i) {
            formats[{x + i, y}] = text.at(i).f;
        }
    });
    view.editor.bufferView().draw(screen);
    // Row 3 is past the end (two lines: "ab" and the empty last one).
    auto at = [&](size_t x, size_t y) { return formats[std::pair{x, y}]; };
    EXPECT_EQ(at(5, 3), Palette::standard);    // The text's
    EXPECT_EQ(at(4 + 9, 3), Palette::outside); // Past the limit
    EXPECT_EQ(at(0, 3), Palette::lineNumbers); // No number there
}

TEST_CASE("the cursor and clicks find the right character") {
    auto view = display_columns_test::View{"あいbc\n\tx\n", "/tmp/c.txt", 20};
    view.rows();
    // On b, after two wide characters: column 4 of the text.
    EXPECT_EQ(view.screen({2, 0}), (Position{8, 0}));
    // On x after a tab: column 4.
    EXPECT_EQ(view.screen({1, 1}), (Position{8, 1}));

    auto &bufferView = view.editor.bufferView();
    // Both halves of い give い; then b.
    EXPECT_EQ(bufferView.cursorFromScreenPosition({6, 0}).pos(),
              (Position{1, 0}));
    EXPECT_EQ(bufferView.cursorFromScreenPosition({7, 0}).pos(),
              (Position{1, 0}));
    EXPECT_EQ(bufferView.cursorFromScreenPosition({8, 0}).pos(),
              (Position{2, 0}));
    // Inside the tab: the tab; past the end: after the text.
    EXPECT_EQ(bufferView.cursorFromScreenPosition({6, 1}).pos(),
              (Position{0, 1}));
    EXPECT_EQ(bufferView.cursorFromScreenPosition({15, 1}).pos(),
              (Position{2, 1}));
}

TEST_CASE("horizontal scrolling counts columns") {
    auto view = display_columns_test::View{"aあいうえおか\n", "/tmp/c.cpp", 6};
    view.rows();
    view.editor.bufferView().scroll(2, 0); // From the second half of あ.
    auto rows = view.rows(true);
    EXPECT_EQ(rows.at(0), " いう "); // え is cut at the right edge.
    // The cursor on う: column 5 of the line, 3 after the scroll.
    EXPECT_EQ(view.screen({3, 0}), (Position{7, 0}));
}

TEST_CASE("an error message is shown on its line when lines wrap") {
    // Line 0 wraps into three rows; the error is on line 1.
    auto view = display_columns_test::View{
        "aaaaaaaaaabbbbbbbbbbcc\nx\n", "/tmp/c.txt", 10};
    view.buffer->diagnostics().push({
        .type = DiagnosticType::Error,
        .source = "test",
        .message = "bad",
        .range = {{0, 1}, {0, 1}},
    });
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    auto messageRow = std::optional<size_t>{};
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        if (x > 4 && static_cast<std::string>(FString{text}) == "bad") {
            messageRow = y;
        }
    });
    view.editor.draw(screen);
    EXPECT_TRUE(messageRow == std::optional<size_t>{3});
}

TEST_CASE("j and k keep the screen column, or the character position") {
    auto buffer = std::make_shared<Buffer>("abcdef\nあいう\nab\nabcdef\n");
    auto editor = Editor{nullptr, buffer};
    // The positions after each move (EXPECT_EQ would move twice on failure).
    auto moves = [&](Position start, std::vector<long> steps) {
        editor.cursor({*buffer, start.x(), start.y()});
        auto ret = std::vector<Position>{};
        for (auto lines : steps) {
            editor.cursor(editor.moveVertically(editor.rawCursor(), lines));
            ret.push_back(editor.cursor().pos());
        }
        return ret;
    };

    // By column (the default): column 4 is う on the wide line, and a short
    // line does not make it forget column 4.
    EXPECT_TRUE(
        (moves({4, 0}, {1, 1, 1, -2, -1}) ==
         std::vector<Position>{{2, 1}, {1, 2}, {4, 3}, {2, 1}, {4, 0}}));
    // Column 3 is the second half of い, which counts as い; back up, it is
    // still column 3. At the top it stays on the line.
    EXPECT_TRUE((moves({3, 0}, {1, -1, -1}) ==
                 std::vector<Position>{{1, 1}, {3, 0}, {3, 0}}));

    // By character: the index is kept, whatever columns it covers.
    editor.verticalByColumn(false);
    EXPECT_TRUE(
        (moves({4, 0}, {1, 2}) == std::vector<Position>{{2, 1}, {4, 3}}));
    EXPECT_TRUE((moves({2, 0}, {1}) == std::vector<Position>{{2, 1}}));
}

TEST_CASE("tabs follow the tab width") {
    auto view = display_columns_test::View{"a\tb\n", "/tmp/c.txt", 20};
    EXPECT_EQ(view.rows().at(0), "a   b");
    view.editor.bufferView().tabWidth(8);
    EXPECT_EQ(view.rows().at(0), "a       b");
    EXPECT_EQ(view.screen({2, 0}), (Position{12, 0}));
}

TEST_CASE("wrapped rows keep the line's indentation, also for the cursor") {
    using namespace display_columns_test;
    // "  " then 16 letters: rows of 10 columns, the rest indented by 2.
    auto view = display_columns_test::View{
        "  abcdefghijklmnop\n", "/tmp/indent.txt", 10};
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    screen.mock_cursor_2.nice();
    auto drawn = std::map<std::pair<size_t, size_t>, std::string>{};
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        if (x >= 4 && !text.empty()) {
            drawn[std::pair{x, y}] = static_cast<std::string>(FString{text});
        }
    });
    view.editor.draw(screen);
    auto at = [&](size_t x, size_t y) { return drawn[std::pair{x, y}]; };
    EXPECT_EQ(at(4, 0), "  abcdefgh");
    EXPECT_EQ(at(6, 1), "ijklmnop"); // Two columns in, as the line
    // The cursor on "i" (character 10) is drawn there too, and a click there
    // gives it back.
    auto &bufferView = view.editor.bufferView();
    const auto screenPosition = bufferView.cursorToScreen({10, 0});
    EXPECT_EQ(screenPosition, Position(6, 1));
    EXPECT_EQ(bufferView.cursorFromScreenPosition({6, 1}).pos(),
              Position(10, 0));
    // In the indentation: the row's first character.
    EXPECT_EQ(bufferView.cursorFromScreenPosition({4, 1}).pos(),
              Position(10, 0));

    // A list item: the rows after the first line up after "- ".
    auto list =
        display_columns_test::View{"- abcdefghijklmnop\n", "/tmp/list.md", 10};
    drawn.clear();
    list.editor.draw(screen);
    EXPECT_EQ(at(4, 0), "- abcdefgh");
    EXPECT_EQ(at(6, 1), "ijklmnop");

    // Indentation over half of the width is not kept.
    auto deep = display_columns_test::View{
        "          abcdefghijkl\n", "/tmp/deep.txt", 10};
    auto deepDrawn = std::map<size_t, size_t>{}; // Row: the x of its text
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        if (x >= 4 && !text.empty() && !deepDrawn.count(y)) {
            deepDrawn[y] = x;
        }
    });
    deep.editor.draw(screen);
    EXPECT_EQ(deepDrawn[1], 4u);
}

TEST_SUIT_END
