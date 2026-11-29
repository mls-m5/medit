#include "keys/event.h"
#include "keys/keymap.h"
#include "mls-unit-test/unittest.h"
#include "mock/script/mockenvironment.h"
#include "modes/imode.h"
#include "modes/mode.h"
#include "modes/parentmode.h"
#include "script/standardcommands.h"

TEST_SUIT_BEGIN(Shortcut)

TEST_CASE("key events describe themselves as shortcuts") {
    ASSERT_EQ((KeyEvent{Key::F4}.description()), "F4");
    ASSERT_EQ((KeyEvent{Key::F11}.description()), "F11");
    ASSERT_EQ((KeyEvent{Key::PageUp}.description()), "PageUp");
    ASSERT_EQ(
        (KeyEvent{Key::KeyCombination, 'O', Modifiers::Ctrl}.description()),
        "Ctrl+O");
    ASSERT_EQ(
        (KeyEvent{Key::KeyCombination, '\t', Modifiers::Ctrl}.description()),
        "Ctrl+Tab");
    ASSERT_EQ(
        (KeyEvent{Key::KeyCombination, ' ', Modifiers::Ctrl}.description()),
        "Ctrl+Space");
    ASSERT_EQ((KeyEvent{Key::Left, {}, Modifiers::Alt}.description()),
              "Alt+Left");
    ASSERT_EQ((KeyEvent{Key::Unknown}.description()), "");
}

TEST_CASE("shortcuts are collected per command without duplicates") {
    auto &sc = StandardCommands::get();
    const auto name = std::string{"shortcut_test_command"};
    ASSERT_EQ(sc.shortcutDescription(name), "");
    sc.shortcut(name, KeyEvent{Key::F7});
    sc.shortcut(name, KeyEvent{Key::KeyCombination, 'Q', Modifiers::Ctrl});
    sc.shortcut(name, KeyEvent{Key::F7});
    ASSERT_EQ(sc.shortcutDescription(name), "F7, Ctrl+Q");
    sc.shortcuts.erase(name);
}

TEST_CASE("the parent mode registers its shortcuts and keeps its bindings") {
    auto mode = createParentMode();
    auto &sc = StandardCommands::get();
    ASSERT_EQ(sc.shortcutDescription("command_palette"), "Ctrl+P");
    ASSERT_EQ(sc.shortcutDescription("show_locator"), "Ctrl+O, Ctrl+K");
    ASSERT_EQ(sc.shortcutDescription("switch_header"), "F4");
    ASSERT_EQ(sc.shortcutDescription("save"), "Ctrl+S");
    // Once anonymous functions, now named commands.
    ASSERT_EQ(sc.shortcutDescription("goto_definition"), "F2");
    ASSERT_EQ(sc.shortcutDescription("switch_editor"), "Ctrl+E");
    ASSERT_EQ(sc.shortcutDescription("auto_complete"), "Ctrl+Space");
    EXPECT_TRUE(sc.namedCommands.contains("show_console"));
    EXPECT_TRUE(sc.namedCommands.contains("auto_complete"));

    // Creating the mode again (one per editor) adds no duplicates.
    auto again = createParentMode();
    ASSERT_EQ(sc.shortcutDescription("show_locator"), "Ctrl+O, Ctrl+K");

    ASSERT_EQ(std::string{mode->name()}, "parent");
}

TEST_CASE(
    "ctrl_keys decides whether medit's or the mode's Ctrl+key goes first") {
    auto ran = std::string{};
    const auto ctrlA = KeyEvent{Key::KeyCombination, 'A', Modifiers::Ctrl};
    auto parent = std::make_shared<Mode>(
        "parent", KeyMap{{{ctrlA, [&ran](auto &&) { ran += "medit "; }}}});
    auto vim = std::make_shared<Mode>(
        "vim",
        KeyMap{{{ctrlA, [&ran](auto &&) { ran += "vim "; }},
                {KeyEvent{Key::Text, 'x'}, [&ran](auto &&) { ran += "x "; }}}},
        parent);
    auto env = std::make_shared<MockEnvironment>();
    auto press = [&](KeyEvent key) {
        env->mock_key_0.onCall([key] { return key; });
        vim->keyPress(env);
    };

    const auto previous = ctrlShortcutsFirst;
    ctrlShortcutsFirst = true;
    press(ctrlA);
    ctrlShortcutsFirst = false;
    press(ctrlA);
    press({Key::Text, 'x'}); // Not a Ctrl key: as before.
    ctrlShortcutsFirst = previous;
    EXPECT_EQ(ran, "medit vim x ");
}

TEST_CASE("a key can be bound to a command that is added later") {
    auto &sc = StandardCommands::get();
    const auto name = std::string{"shortcut_test_later"};
    auto bound = sc.f(name); // As parentmode binds a plugin's command.
    auto calls = 0;
    sc.addCommand(
        name, [&calls](auto &&) { ++calls; }, nullptr);
    bound(nullptr);
    ASSERT_EQ(calls, 1);
    sc.namedCommands.erase(name);
}

TEST_SUIT_END
