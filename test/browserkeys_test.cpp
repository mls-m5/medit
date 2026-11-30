#include "mls-unit-test/unittest.h"
#include "screen/browserkeys.h"

TEST_SUIT_BEGIN(BrowserKeys)

TEST_CASE("text keys come as text, not as keys") {
    EXPECT_FALSE(browserKey("a", false, false, false).has_value());
    EXPECT_FALSE(browserKey("Å", false, false, true).has_value());
    EXPECT_FALSE(browserKey(" ", false, false, false).has_value());
    // AltGr is Ctrl+Alt in browsers: @ on a Swedish keyboard.
    EXPECT_FALSE(browserKey("@", true, true, false).has_value());
    EXPECT_FALSE(browserKey("Shift", false, false, true).has_value());
    EXPECT_FALSE(browserKey("Dead", false, false, false).has_value());
}

TEST_CASE("named keys and combinations as the SDL screen gives them") {
    EXPECT_TRUE(*browserKey("ArrowUp", false, false, false) ==
                KeyEvent{Key::Up});
    EXPECT_TRUE(*browserKey("ArrowUp", false, true, false) ==
                (KeyEvent{Key::Up, {}, Modifiers::Alt}));
    EXPECT_TRUE(*browserKey("Enter", false, false, false) ==
                (KeyEvent{Key::Text, '\n'}));
    EXPECT_TRUE(*browserKey("Tab", false, false, false) ==
                (KeyEvent{Key::Tab, '\t'}));
    EXPECT_TRUE(*browserKey("Tab", false, false, true) ==
                (KeyEvent{Key::KeyCombination, '\t', Modifiers::Shift}));
    EXPECT_TRUE(*browserKey("Backspace", true, false, false) ==
                (KeyEvent{Key::KeyCombination, '\b', Modifiers::Ctrl}));
    EXPECT_TRUE(*browserKey("F8", false, false, true) ==
                (KeyEvent{Key::F8, {}, Modifiers::Shift}));
    EXPECT_TRUE(*browserKey("p", true, false, false) ==
                (KeyEvent{Key::KeyCombination, 'P', Modifiers::Ctrl}));
    EXPECT_TRUE(*browserKey("f", false, true, false) ==
                (KeyEvent{Key::KeyCombination, 'F', Modifiers::Alt}));
    EXPECT_TRUE(*browserKey("Escape", false, false, false) ==
                KeyEvent{Key::Escape});
}

TEST_SUIT_END
