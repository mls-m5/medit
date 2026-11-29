#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "views/editor.h"
#include "views/sidebar.h"
#include <map>
#include <memory>
#include <string>

namespace scrollbar_test {

std::shared_ptr<Buffer> lines(size_t count) {
    auto text = std::string{};
    for (size_t i = 0; i < count; ++i) {
        text += "line " + std::to_string(i) + "\n";
    }
    return std::make_shared<Buffer>(FString{text});
}

/// What was drawn in `column`, by row, and the widest text drawn elsewhere.
struct Drawn {
    std::map<size_t, FString> column;
    size_t rightmostText = 0;
};

Drawn draw(Editor &editor, size_t column) {
    auto screen = MockScreen{};
    auto drawn = Drawn{};
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        if (x == column) {
            drawn.column[y] = FString{text};
        }
        else if (x > 0 && x < column && !text.empty()) {
            drawn.rightmostText =
                std::max(drawn.rightmostText, x + text.size() - 1);
        }
    });
    editor.draw(screen);
    return drawn;
}

void error(Buffer &buffer, size_t line) {
    auto &diagnostics = buffer.diagnostics();
    diagnostics.push({
        .type = DiagnosticType::Error,
        .source = "test",
        .message = "bad",
        .range = {{0, line}, {0, line}},
    });
}

} // namespace scrollbar_test

TEST_SUIT_BEGIN(Scrollbar)

TEST_CASE("the indicator shows the visible part and errors in braille") {
    auto buffer = scrollbar_test::lines(99); // 100 lines with the last.
    auto editor = Editor{nullptr, buffer};
    editor.showLines(true);
    editor.showScrollbar(true);
    editor.width(30);
    editor.height(10);
    scrollbar_test::error(*buffer, 50);
    scrollbar_test::error(*buffer, 51);
    scrollbar_test::error(*buffer, 52);

    const auto drawn = scrollbar_test::draw(editor, 29);
    ASSERT_EQ(drawn.column.size(), 10u);
    // The window is a tenth of the text: one row of thumb, at the top.
    EXPECT_TRUE(drawn.column.at(0).front().f == Palette::scrollbarThumb);
    EXPECT_TRUE(drawn.column.at(1).front().f == Palette::scrollbar);
    // Three errors in the part for row 5: three braille dots.
    ASSERT_EQ(static_cast<std::string>(drawn.column.at(5)), "⠇");
    EXPECT_TRUE(drawn.column.at(5).front().f == Palette::scrollbarError);
    // Text never reaches the indicator's column.
    EXPECT_TRUE(drawn.rightmostText < 29);
}

TEST_CASE("a click on the indicator scrolls there and leaves the cursor") {
    auto buffer = scrollbar_test::lines(99);
    auto editor = Editor{nullptr, buffer};
    editor.showScrollbar(true);
    editor.width(30);
    editor.height(10);
    editor.mouseDown(29, 9); // The bottom of the track: lines 85 to 94.
    ASSERT_EQ(editor.bufferView().yScroll(), 85u);
    ASSERT_EQ(editor.cursor().y(), 0u);

    const auto drawn = scrollbar_test::draw(editor, 29);
    EXPECT_TRUE(drawn.column.at(9).front().f == Palette::scrollbarThumb);
    EXPECT_TRUE(drawn.column.at(0).front().f == Palette::scrollbar);
    // Drawing did not scroll back to the cursor: it did not move.
    ASSERT_EQ(editor.bufferView().yScroll(), 85u);
}

TEST_CASE("the indicator column stays plain when everything fits") {
    auto buffer = scrollbar_test::lines(3);
    auto editor = Editor{nullptr, buffer};
    editor.showScrollbar(true);
    editor.width(30);
    editor.height(10);
    const auto drawn = scrollbar_test::draw(editor, 29);
    ASSERT_EQ(drawn.column.size(), 10u);
    EXPECT_TRUE(drawn.column.at(0).front().f == Palette::standard);
    editor.mouseDown(29, 5);
    ASSERT_EQ(editor.bufferView().yScroll(), 0u);
}

TEST_CASE("the tree's divider is its scroll indicator") {
    auto sidebar = SideBar{nullptr};
    sidebar.width(20);
    sidebar.height(6); // A title and five rows.
    auto paths = std::vector<std::filesystem::path>{};
    for (int i = 0; i < 19; ++i) {
        paths.push_back("/tmp/tree/f" + std::to_string(i + 10));
    }
    sidebar.files("/tmp/tree", paths); // The root and 19 files.

    auto thumbRows = [&sidebar] {
        auto screen = MockScreen{};
        auto rows = std::vector<size_t>{};
        screen.mock_draw_3.nice();
        screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
            if (x == 19 && text.front().f == Palette::scrollbarThumb) {
                rows.push_back(y);
            }
        });
        sidebar.draw(screen);
        return rows;
    };
    EXPECT_TRUE((thumbRows() == std::vector<size_t>{1}));

    sidebar.dividerClicked(5); // The bottom row.
    ASSERT_EQ(sidebar.yScroll(), 14u);
    EXPECT_TRUE((thumbRows() == std::vector<size_t>{5}));
}

TEST_CASE("the mouse wheel scrolls, and the cursor stays while it is seen") {
    auto buffer = scrollbar_test::lines(99);
    auto editor = Editor{nullptr, buffer};
    editor.width(30);
    editor.height(10);
    editor.cursor({*buffer, 0, 5});

    editor.scrollLines(-3); // Down
    EXPECT_EQ(editor.bufferView().yScroll(), 3u);
    EXPECT_EQ(editor.cursor().y(), 5u); // Still in view

    editor.scrollLines(-10);
    EXPECT_EQ(editor.bufferView().yScroll(), 13u);
    EXPECT_EQ(editor.cursor().y(), 13u); // Moved to the top row

    editor.scrollLines(1000); // Up, not past the start
    EXPECT_EQ(editor.bufferView().yScroll(), 0u);
    EXPECT_EQ(editor.cursor().y(), 9u); // To the bottom row

    editor.scrollLines(-1000); // Down, the last line at the bottom
    EXPECT_EQ(editor.bufferView().yScroll(), 90u);

    // Drawing does not scroll back to the cursor.
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    editor.draw(screen);
    EXPECT_EQ(editor.bufferView().yScroll(), 90u);
}

TEST_SUIT_END
