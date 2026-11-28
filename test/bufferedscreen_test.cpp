#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "screen/bufferedscreen.h"
#include "text/displaycolumns.h"
#include <map>
#include <string>

namespace buffered_screen_test {

/// A BufferedScreen over a mock, and the rows it sends on refresh.
struct Fixture {
    MockScreen backend;
    IScreen::CallbackT resize;
    std::map<size_t, FString> sent;
    BufferedScreen screen{&backend};
    size_t width;

    explicit Fixture(size_t width = 6, size_t height = 2)
        : width{width} {
        backend.mock_subscribe_1.onCall(
            [this](IScreen::CallbackT f) { resize = std::move(f); });
        backend.mock_draw_3.onCall([this](size_t x, size_t y, FStringView s) {
            EXPECT_EQ(x, 0u);
            sent[y] = FString{s};
        });
        backend.mock_cursor_2.nice();
        backend.mock_refresh_0.nice();
        screen.subscribe([](auto) {});
        resize({ResizeEvent{width, height}});
    }

    std::string row(size_t y = 0) {
        sent.clear();
        screen.refresh();
        return static_cast<std::string>(sent.at(y));
    }

    /// The columns of the row sent: always the screen's width.
    size_t columns(size_t y = 0) {
        return textColumns(sent.at(y));
    }
};

} // namespace buffered_screen_test

TEST_SUIT_BEGIN(BufferedScreen)

TEST_CASE("plain text is sent as drawn") {
    buffered_screen_test::Fixture f;
    f.screen.draw(0, 0, FString{"abcdefgh"});
    f.screen.draw(2, 1, FString{"xy"});
    EXPECT_EQ(f.row(0), "abcdef");
    EXPECT_EQ(f.row(1), "  xy  ");
}

TEST_CASE("a wide character takes two columns") {
    buffered_screen_test::Fixture f;
    f.screen.draw(0, 0, FString{"あい|"});
    EXPECT_EQ(f.row(), "あい| ");
    EXPECT_EQ(f.columns(), 6u);

    // Text drawn after it, by another view, stays in its column.
    f.screen.draw(0, 1, FString{"日"});
    f.screen.draw(3, 1, FString{"|"});
    EXPECT_EQ(f.row(1), "日 |  ");
    EXPECT_EQ(f.columns(1), 6u);
}

TEST_CASE("drawing over half of a wide character leaves a space") {
    buffered_screen_test::Fixture f;
    f.screen.draw(0, 0, FString{"あい"});
    f.screen.draw(1, 0, FString{"x"}); // The second half of あ.
    EXPECT_EQ(f.row(), " xい  ");

    f.screen.draw(2, 0, FString{"y"}); // The first half of い.
    EXPECT_EQ(f.row(), " xy   ");
    EXPECT_EQ(f.columns(), 6u);

    // A wide character drawn over another one's second half.
    f.screen.draw(0, 1, FString{"あ"});
    f.screen.draw(1, 1, FString{"い"});
    EXPECT_EQ(f.row(1), " い   ");
    EXPECT_EQ(f.columns(1), 6u);
}

TEST_CASE("a wide character in the last column becomes a space") {
    buffered_screen_test::Fixture f;
    f.screen.draw(4, 0, FString{"xあ"});
    EXPECT_EQ(f.row(), "    x ");
    f.screen.draw(4, 0, FString{"あ"});
    EXPECT_EQ(f.row(), "    あ");
}

TEST_CASE("a combining mark stays with its character") {
    buffered_screen_test::Fixture f;
    f.screen.draw(0, 0, FString{"e\xcc\x81x"}); // e, combining acute, x.
    EXPECT_EQ(f.row(), "e\xcc\x81x    ");
    EXPECT_EQ(f.columns(), 6u);

    // Drawn over, the mark goes with the character.
    f.screen.draw(0, 0, FString{"a"});
    EXPECT_EQ(f.row(), "ax    ");

    // A mark at the start of a draw has no character to go with.
    f.screen.draw(3, 0, FString{"\xcc\x81z"});
    EXPECT_EQ(f.row(), "ax z  ");
}

TEST_CASE("clearing removes wide characters and marks") {
    buffered_screen_test::Fixture f;
    f.screen.draw(0, 0, FString{"あe\xcc\x81"});
    f.screen.clear();
    f.screen.draw(0, 0, FString{"abc"});
    EXPECT_EQ(f.row(), "abc   ");
}

TEST_CASE("a row drawn over with plain text is plain again") {
    buffered_screen_test::Fixture f;
    f.screen.draw(0, 0, FString{"あい"});
    EXPECT_EQ(f.row(), "あい  ");
    f.screen.draw(0, 0, FString{"abcdef"});
    EXPECT_EQ(f.row(), "abcdef");
    EXPECT_EQ(f.row(), "abcdef");
}

TEST_SUIT_END
