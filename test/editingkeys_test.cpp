#include "mls-unit-test/unittest.h"
#include "plugin/markdowntools.h"
#include "script/indent.h"
#include "script/standardcommands.h"
#include "text/buffer.h"
#include "views/editor.h"
#include <string>

namespace editing_keys_test {

/// The window with `text` in its editor, in normal mode.
struct Fixture : sidebar_focus_test::WindowFixture {
    Editor &editor = *window.currentEditor();

    explicit Fixture(const std::string &text) {
        // toggle_checkmark is a plugin's (see registerDefaultPlugins).
        static const auto registered = [] {
            registerMarkdownTools(StandardCommands::get());
            return true;
        }();
        (void)registered;
        editor.buffer().text(std::string{text});
        editor.cursor(Cursor{editor.buffer(), 0, 0});
    }

    std::string text() {
        return editor.buffer().text();
    }

    void ctrlL() {
        key({Key::KeyCombination, 'L', Modifiers::Ctrl});
    }

    void type(std::string_view keys) {
        for (char c : keys) {
            key({Key::Text, c});
        }
    }
};

} // namespace editing_keys_test

// After sidebarfocus_test.cpp: uses its window fixture.
TEST_SUIT_BEGIN(EditingKeys)

TEST_CASE("Ctrl+L checks and unchecks a box") {
    editing_keys_test::Fixture f{"  - [ ] todo\n"};
    f.ctrlL();
    EXPECT_EQ(f.text(), "  - [x] todo\n");
    f.ctrlL();
    EXPECT_EQ(f.text(), "  - [ ] todo\n");
}

TEST_CASE("Ctrl+L makes a line without a box an unchecked item") {
    editing_keys_test::Fixture f{"  write tests\n- listed\n* starred\n\n"};
    f.editor.cursor(Cursor{f.editor.buffer(), 4, 0}); // On "i"
    f.ctrlL();
    EXPECT_EQ(f.text(), "  - [ ] write tests\n- listed\n* starred\n\n");
    EXPECT_EQ(f.editor.cursor().pos(), (Position{10, 0})); // Still on "i"
    f.ctrlL();
    EXPECT_EQ(f.text(), "  - [x] write tests\n- listed\n* starred\n\n");

    f.editor.cursor(Cursor{f.editor.buffer(), 0, 1});
    f.ctrlL(); // A list item gets a box.
    f.editor.cursor(Cursor{f.editor.buffer(), 0, 2});
    f.ctrlL();
    f.editor.cursor(Cursor{f.editor.buffer(), 0, 3});
    f.ctrlL(); // An empty line too.
    EXPECT_EQ(f.text(),
              "  - [x] write tests\n- [ ] listed\n* [ ] starred\n- [ ] \n");
}

TEST_CASE("a dash inside a word is not a list") {
    editing_keys_test::Fixture f{"a-b [ ] c\n"};
    f.ctrlL();
    EXPECT_EQ(f.text(), "- [ ] a-b [ ] c\n");
}

TEST_CASE("Tab and Shift+Tab indent the lines of a selection") {
    editing_keys_test::Fixture f{"one\ntwo\nthree\n"};
    f.editor.bufferView().tabWidth(4);
    f.type("Vj");
    f.key({Key::Tab, "\t"});
    EXPECT_EQ(f.text(), "    one\n    two\nthree\n");
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()),
              "visual block"); // Still selected: Tab again goes on.
    f.key({Key::Tab, "\t"});
    EXPECT_EQ(f.text(), "        one\n        two\nthree\n");
    f.key({Key::KeyCombination, '\t', Modifiers::Shift});
    f.key({Key::KeyCombination, '\t', Modifiers::Shift});
    f.key({Key::KeyCombination, '\t', Modifiers::Shift}); // Nothing left
    EXPECT_EQ(f.text(), "one\ntwo\nthree\n");
}

TEST_CASE("the selection stays on its text when Tab moves it") {
    editing_keys_test::Fixture f{"abc def\nghi\n"};
    f.editor.bufferView().tabWidth(2);
    f.editor.cursor(Cursor{f.editor.buffer(), 4, 0});
    f.type("vl"); // "de"
    f.key({Key::Tab, "\t"});
    EXPECT_EQ(f.text(), "  abc def\nghi\n");
    EXPECT_EQ(f.editor.cursor().pos(), (Position{7, 0}));
    ASSERT_EQ(f.editor.selectionAnchor().has_value(), true);
    EXPECT_EQ(f.editor.selectionAnchor()->pos(), (Position{6, 0}));
    f.type("d");
    EXPECT_EQ(f.text(), "  abc f\nghi\n");
}

TEST_CASE("Makefiles are indented with tabs") {
    EXPECT_TRUE(wantsTabs("Makefile"));
    EXPECT_TRUE(wantsTabs("/x/GNUmakefile"));
    EXPECT_TRUE(wantsTabs("rules.mk"));
    EXPECT_FALSE(wantsTabs("main.cpp"));
    EXPECT_FALSE(wantsTabs("CMakeLists.txt"));
}

TEST_SUIT_END
