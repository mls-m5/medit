#include "core/meditlog.h"
#include "files/config.h"
#include "main.h"
#include "mls-unit-test/unittest.h"
#include "modes/humanmode.h"
#include "plugin/markdowntools.h"
#include "script/indent.h"
#include "script/standardcommands.h"
#include "text/buffer.h"
#include "text/cursorrangeops.h"
#include "views/editor.h"
#include "views/findbar.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>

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

/// The rows of the screen as drawn, by row: one character a cell.
std::map<size_t, std::string> drawnRows(Fixture &f) {
    auto cells = std::map<size_t, std::vector<std::string>>{};
    f.screen.mock_draw_3.nice();
    f.screen.mock_cursorStyle_1.nice();
    f.screen.mock_cursor_2.nice();
    f.screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        auto &row = cells[y];
        for (const auto &c : text) {
            if (row.size() <= x) {
                row.resize(x + 1, " ");
            }
            row[x++] = std::string{std::string_view{c.c}};
        }
    });
    f.window.draw(f.screen);
    auto rows = std::map<size_t, std::string>{};
    for (auto &[y, row] : cells) {
        for (auto &cell : row) {
            rows[y] += cell;
        }
    }
    return rows;
}

bool contains(const std::map<size_t, std::string> &rows,
              std::string_view text) {
    for (auto &[y, row] : rows) {
        if (row.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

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

TEST_CASE("Tab in insert mode gives spaces to the next tab stop") {
    editing_keys_test::Fixture f{"ab\n"};
    f.editor.bufferView().tabWidth(4);
    f.type("A");
    f.key({Key::Tab, "\t"});
    f.type("c");
    f.key({Key::Tab, "\t"});
    f.key({Key::Escape});
    EXPECT_EQ(f.text(), "ab  c   \n");
    // Repeated with . as typed.
    f.editor.buffer().text(std::string{"ab  c   \nxy\n"});
    f.editor.cursor(Cursor{f.editor.buffer(), 1, 1});
    f.type(".");
    EXPECT_EQ(f.text(), "ab  c   \nxy  c   \n");
}

TEST_CASE("Tab gives a tab in a file indented with tabs") {
    editing_keys_test::Fixture f{"a\n\tb\n\tc\n    d\n"};
    f.editor.bufferView().tabWidth(4);
    f.type("I");
    f.key({Key::Tab, "\t"});
    f.key({Key::Escape});
    EXPECT_EQ(f.text(), "\ta\n\tb\n\tc\n    d\n");
    f.type("jjjV");
    f.key({Key::Tab, "\t"}); // A selection too
    EXPECT_EQ(f.text(), "\ta\n\tb\n\tc\n\t    d\n");
}

TEST_CASE("Makefiles are indented with tabs") {
    EXPECT_TRUE(wantsTabs("Makefile"));
    EXPECT_TRUE(wantsTabs("/x/GNUmakefile"));
    EXPECT_TRUE(wantsTabs("rules.mk"));
    EXPECT_FALSE(wantsTabs("main.cpp"));
    EXPECT_FALSE(wantsTabs("CMakeLists.txt"));

    // Others by what they have; spaces if nothing tells.
    auto buffer = Buffer{};
    EXPECT_FALSE(isIndentedWithTabs(buffer));
    buffer.text(std::string{"a\nb\n"});
    EXPECT_FALSE(isIndentedWithTabs(buffer));
    buffer.text(std::string{"\ta\n  b\n"});
    EXPECT_FALSE(isIndentedWithTabs(buffer)); // As many: spaces
    buffer.text(std::string{"\ta\n\tb\n  c\n"});
    EXPECT_TRUE(isIndentedWithTabs(buffer));
}

TEST_CASE("find in project from the palette shows the whole word under the "
          "cursor") {
    editing_keys_test::Fixture f{"#include <a>\n"};
    f.type("fl"); // In the middle of "include"
    f.typePalette("find_in_project");
    f.key({Key::Text, '\n'});
    ASSERT_NE(f.window.popup(), nullptr);
    auto *bar = dynamic_cast<FindBar *>(f.window.popup()->content());
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->query(), "include");

    // Drawn from its start, not scrolled to where the cursor was before
    // the field had a width.
    auto drawn = std::vector<std::string>{};
    f.screen.mock_draw_3.nice();
    f.screen.mock_cursorStyle_1.nice();
    f.screen.mock_draw_3.onCall([&](size_t, size_t y, FStringView text) {
        if (y == bar->y()) {
            drawn.push_back(static_cast<std::string>(FString{text}));
        }
    });
    f.window.draw(f.screen);
    EXPECT_TRUE(std::find(drawn.begin(), drawn.end(), "include") !=
                drawn.end());
}

TEST_CASE("the find bar's rows: Tab, Shift+Tab and a click move between") {
    editing_keys_test::Fixture f{"abc\n"};
    f.typePalette("find_in_project");
    f.key({Key::Text, '\n'});
    ASSERT_NE(f.window.popup(), nullptr);
    auto *bar = dynamic_cast<FindBar *>(f.window.popup()->content());
    ASSERT_NE(bar, nullptr);
    f.screen.mock_draw_3.nice();
    f.screen.mock_cursorStyle_1.nice();
    f.window.draw(f.screen); // Placed

    f.key({Key::Text, 'a'});
    f.key({Key::Tab, '\t'});
    f.key({Key::Text, 'b'});
    f.key({Key::Tab, '\t', Modifiers::Shift}); // Back, not an indent
    f.key({Key::Text, 'c'});
    EXPECT_EQ(bar->query(), "ac");
    EXPECT_EQ(bar->second(), "b");
    // The terminal's and the browser's Shift+Tab
    f.key({Key::KeyCombination, '\t', Modifiers::Shift});
    f.key({Key::KeyCombination, '\t', Modifiers::Shift});
    f.key({Key::Text, 'x'});
    EXPECT_EQ(bar->query(), "acx");

    // A click on the second row's field, then on the first's
    f.window.mouseDown(static_cast<int>(bar->x() + 10),
                       static_cast<int>(bar->y() + 1));
    f.key({Key::Text, 'd'});
    EXPECT_EQ(bar->second(), "bd");
    f.window.mouseDown(static_cast<int>(bar->x()),
                       static_cast<int>(bar->y()));
    f.key({Key::Text, 'e'});
    EXPECT_EQ(bar->query(), "eacx"); // Where it was clicked: the start
    f.key({Key::Escape});
}

TEST_CASE("Ctrl+F starts with the word under the cursor, vim's / empty") {
    editing_keys_test::Fixture f{"call draw_line(x);\n"};
    f.editor.cursor(Cursor{f.editor.buffer(), 7, 0});
    f.key({Key::KeyCombination, 'F', Modifiers::Ctrl});
    ASSERT_NE(f.window.popup(), nullptr);
    auto *bar = dynamic_cast<FindBar *>(f.window.popup()->content());
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->query(), "draw_line");
    f.key({Key::Escape});

    f.key({Key::Text, '/'});
    ASSERT_NE(f.window.popup(), nullptr);
    bar = dynamic_cast<FindBar *>(f.window.popup()->content());
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->query(), "");
    f.key({Key::Escape});
}

TEST_CASE("switch_vim_mode switches to human mode and back, kept globally") {
    editing_keys_test::Fixture f{"abc\n"};
    auto run = [&](const char *name) {
        StandardCommands::get().namedCommands.at(name).f(f.window._env);
    };
    run("switch_vim_mode");
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "human");
    f.type("dd"); // Typed, not vim's dd
    EXPECT_EQ(f.text(), "ddabc\n");
    f.key({Key::Escape}); // Stays in human mode
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "human");
    auto global = std::ifstream{globalSettingsPath()};
    auto content = std::string{std::istreambuf_iterator<char>{global}, {}};
    EXPECT_NE(content.find("\"human\""), std::string::npos);

    run("switch_vim_mode");
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "normal");
    f.type("x"); // vim's x again: the a under the cursor
    EXPECT_EQ(f.text(), "ddbc\n");
}

TEST_CASE("in a shared session each window has its own vim or human mode") {
    editing_keys_test::Fixture f{"abc\n"};
    MockScreen otherScreen;
    otherScreen.mock_palette_1.expectNum(1);
    otherScreen.mock_title_1.nice();
    f.screen.mock_title_1.nice();
    MainWindow other{f.core, otherScreen, f.context};
    other.resize(100, 30);
    f.window.sharedSession(true);
    other.sharedSession(true);
    const auto settingsBefore = [] {
        auto file = std::ifstream{globalSettingsPath()};
        return std::string{std::istreambuf_iterator<char>{file}, {}};
    }();

    StandardCommands::get()
        .namedCommands.at("switch_vim_mode")
        .f(f.window._env);
    EXPECT_TRUE(f.window.isHuman());
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "human");
    EXPECT_FALSE(other.isHuman());
    EXPECT_EQ(static_cast<std::string>(other.currentEditor()->mode().name()),
              "normal");

    // Not written for everyone, and kept when the settings are applied again
    auto file = std::ifstream{globalSettingsPath()};
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>{file}, {}),
              settingsBefore);
    f.window.applyEditorSettings();
    other.applyEditorSettings();
    EXPECT_TRUE(f.window.isHuman());
    EXPECT_FALSE(other.isHuman());
}

TEST_CASE("quit ends this window's session when it has one") {
    editing_keys_test::Fixture f{"abc\n"};
    auto ended = 0;
    f.window.onQuit([&] { ++ended; });
    StandardCommands::get().namedCommands.at("quit").f(f.window._env);
    EXPECT_EQ(ended, 1);
    EXPECT_FALSE(medit::main::shouldQuit);
}

TEST_CASE("console output goes to its tab and marks a hidden one") {
    editing_keys_test::Fixture f{"abc\n"};
    auto &window = f.window;
    auto tab = [&](std::string_view name) -> MainWindow::ConsoleTab & {
        for (auto &t : window._consoleTabs) {
            if (t.name == name) {
                return t;
            }
        }
        throw std::runtime_error{"no tab"};
    };
    window.showConsoleTab("build");
    window.consoleWrite("build", FString{"compiling"});
    window.consoleWrite("application", FString{"hello"});
    EXPECT_EQ(window._console->buffer().text(), tab("build").buffer->text());
    EXPECT_NE(tab("build").buffer->text().find("compiling"), std::string::npos);
    EXPECT_NE(tab("application").buffer->text().find("hello"),
              std::string::npos);
    EXPECT_TRUE(tab("application").unread); // Hidden: marked, not shown
    EXPECT_FALSE(tab("application").error);
    EXPECT_FALSE(tab("build").unread);

    window.consoleWrite("application", FString{"oops", Palette::error});
    EXPECT_TRUE(tab("application").error);
    window.showConsoleTab("application");
    EXPECT_FALSE(tab("application").unread);
    EXPECT_EQ(window._console->buffer().text(),
              tab("application").buffer->text());
}

TEST_CASE("log messages go to their channel's tab; medit's errors show it") {
    editing_keys_test::Fixture f{"abc\n"};
    auto &window = f.window;
    window.showConsoleTab("build");
    window.logMessage(
        {.channel = std::string{Channel::lsp}, .text = "clangd started"});
    EXPECT_FALSE(window._env->showConsole());
    window.logMessage({.channel = std::string{Channel::editor},
                       .level = LogLevel::error,
                       .text = "could not save"});
    EXPECT_TRUE(window._env->showConsole());
    EXPECT_NE(window._console->buffer().text().find("could not save"),
              std::string::npos);

    // A guest of a shared session does not get the server's messages.
    window.sharedSessionGuest(true);
    window.logMessage({.channel = std::string{Channel::server},
                       .text = "sharing at http://...?token=secret"});
    for (auto &tab : window._consoleTabs) {
        EXPECT_EQ(tab.buffer->text().find("secret"), std::string::npos);
    }
}

TEST_CASE("Ctrl+PageDown in the console goes to the next tab with output") {
    editing_keys_test::Fixture f{"abc\n"};
    auto &window = f.window;
    window.consoleWrite("git", FString{"pushed"});
    window.showConsoleTab("build");
    window.showConsole(true);
    auto current = [&] {
        return window._consoleTabs.at(window._currentConsoleTab).name;
    };
    f.key({Key::PageDown, {}, Modifiers::Ctrl});
    EXPECT_EQ(current(), "medit"); // Always on the bar
    f.key({Key::PageDown, {}, Modifiers::Ctrl});
    EXPECT_EQ(current(), "git"); // Had output; LSP and the others had none
    f.key({Key::PageDown, {}, Modifiers::Ctrl});
    EXPECT_EQ(current(), "build");
    f.key({Key::PageUp, {}, Modifiers::Ctrl});
    EXPECT_EQ(current(), "git");
}

TEST_CASE("the console's bar shows its tabs, and a click shows one") {
    editing_keys_test::Fixture f{"abc\n"};
    auto &window = f.window;
    window.showConsole(false);
    window.resize(100, 30);
    window.consoleWrite("application", FString{"hello"});
    auto rows = drawnRows(f);
    const auto barRow = window._layout.editorHeight;
    ASSERT_NE(rows.count(barRow), 0u);
    const auto &bar = rows.at(barRow);
    EXPECT_NE(bar.find("Build"), std::string::npos);
    EXPECT_NE(bar.find("Application•"), std::string::npos);

    const auto x = static_cast<int>(bar.find("Application"));
    window.mouseDown(x, static_cast<int>(barRow));
    EXPECT_EQ(window._consoleTabs.at(window._currentConsoleTab).name,
              "application");
}

TEST_CASE("a guest may open files in the project, not outside it") {
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice(); // The title follows the file
    auto &window = f.window;
    const auto root = window._env->core().project().settings().root;
    const auto inside = root / "medit-guest-test.txt";
    const auto outside =
        std::filesystem::temp_directory_path() / "medit-guest-outside.txt";
    std::ofstream{inside} << "inside\n";
    std::ofstream{outside} << "outside\n";

    window.sharedSessionGuest(true);
    EXPECT_FALSE(window.open(outside));
    EXPECT_FALSE(window.open(root / ".." / outside.filename()));
    EXPECT_FALSE(window.mayRestart("restart_medit"));
    EXPECT_TRUE(window.open(inside));

    // Underneath too: what bypasses the window's checks still goes through
    // its file system (RestrictedFileSystem).
    EXPECT_EQ(window._env->core().files().open(outside, &window.fileSystem()),
              nullptr);
    EXPECT_FALSE(window.fileSystem().write(outside, "planted"));
    EXPECT_NE(window._env->core().files().open(inside, &window.fileSystem()),
              nullptr);

    window.sharedSessionGuest(false); // The host may
    EXPECT_TRUE(window.open(outside));

    std::filesystem::remove(inside);
    std::filesystem::remove(outside);
}

TEST_CASE("share_allowed_paths lets guests into more folders, not medit's") {
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice();
    auto &window = f.window;
    const auto extra = f.home.path / "library";
    std::filesystem::create_directories(extra);
    std::ofstream{extra / "lib.h"} << "lib\n";
    const auto global = globalSettingsPath();
    std::filesystem::create_directories(global.parent_path());
    std::ofstream{global} << R"({"share_allowed_paths": "~/library"})";
    f.core.project().refreshNow();

    window.sharedSessionGuest(true);
    EXPECT_TRUE(window.fileSystem().read(extra / "lib.h").has_value());
    EXPECT_TRUE(window.open(extra / "lib.h"));
    // Never medit's own settings, though they are in the home directory
    EXPECT_FALSE(window.fileSystem().read(global).has_value());
    EXPECT_FALSE(window.fileSystem().write(global, "{}"));
}

TEST_CASE("Escape with nothing to cancel hides the console") {
    editing_keys_test::Fixture f{"abc\n"};
    f.window.showConsole(true); // Focused
    f.key({Key::Escape});
    EXPECT_FALSE(f.window._env->showConsole());

    // From the editor too, but not the Escape that leaves insert mode
    f.window.showConsole(false);
    f.type("i");
    f.key({Key::Escape});
    EXPECT_TRUE(f.window._env->showConsole());
    f.key({Key::Escape});
    EXPECT_FALSE(f.window._env->showConsole());
}

TEST_CASE("each window shows the other users' cursors in its buffer") {
    editing_keys_test::Fixture f{"one\ntwo\nthree\n"};
    f.screen.mock_title_1.nice();
    auto otherScreen = std::make_unique<MockScreen>();
    otherScreen->mock_palette_1.expectNum(1);
    otherScreen->mock_title_1.nice();
    auto other = std::make_unique<MainWindow>(f.core, *otherScreen, f.context);
    other->resize(100, 30);
    f.window.userId(1);
    other->userId(2);
    other->userName("Anna");
    other->currentEditor()->buffer(f.editor.buffer().shared_from_this());
    other->currentEditor()->cursor(Cursor{f.editor.buffer(), 2, 1});

    // What is drawn: Anna's name after the line her cursor is on
    auto rows = drawnRows(f);
    auto row = [&](std::string_view text) {
        for (auto &[y, content] : rows) {
            if (content.find(text) != std::string::npos) {
                return std::optional{y};
            }
        }
        return std::optional<size_t>{};
    };
    ASSERT_TRUE(row("◂ Anna").has_value());
    EXPECT_EQ(row("◂ Anna"), row("two"));

    // Gone with the window
    other.reset();
    rows = drawnRows(f);
    EXPECT_FALSE(row("◂ Anna").has_value());
}

TEST_CASE("everyone in the lounge shares one buffer, kept in memory") {
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice();
    auto otherScreen = MockScreen{};
    otherScreen.mock_palette_1.expectNum(1);
    otherScreen.mock_title_1.nice();
    auto other = MainWindow{f.core, otherScreen, f.context};
    other.resize(100, 30);

    f.window.showLounge();
    other.showLounge();
    auto &lounge = f.window.currentEditor()->buffer();
    EXPECT_EQ(&lounge, &other.currentEditor()->buffer());
    insert(Cursor{lounge, 0, 0}, FString{"hello there"});
    EXPECT_EQ(other.currentEditor()->buffer().text(), "hello there");
    EXPECT_TRUE(lounge.save()); // "Saved": it stays in memory
    EXPECT_FALSE(
        std::filesystem::exists(f.window.currentEditor()->buffer().path()));
    EXPECT_EQ(f.window.currentEditor()->headerText(), "lounge");
}

TEST_CASE("logging from another thread while windows come and go") {
    // A language server logs on its thread while a user of a shared
    // session quits: the windows' list of log callbacks changed under it.
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice();
    auto stop = std::atomic<bool>{false};
    auto logger = std::thread{[&] {
        while (!stop) {
            f.core.printToAllLogs(LogMessage{
                .channel = std::string{Channel::lsp}, .text = "busy"});
        }
    }};
    for (int i = 0; i < 40; ++i) {
        auto screen = MockScreen{};
        screen.mock_palette_1.expectNum(1);
        screen.mock_title_1.nice();
        auto window = std::make_unique<MainWindow>(f.core, screen, f.context);
        window.reset();
    }
    stop = true;
    logger.join();
    EXPECT_TRUE(true); // No crash
}

TEST_CASE("a status message's timer does nothing for a window that is gone") {
    // The timer cleared the message from its own thread, five seconds
    // later, also in a window a user of a shared session had closed.
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice();
    f.timer.start();
    {
        auto screen = MockScreen{};
        screen.mock_palette_1.expectNum(1);
        screen.mock_title_1.nice();
        auto window = MainWindow{f.core, screen, f.context};
        window.statusMessage(FString{"bye"});
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{5300});
    f.gui.work(false);
    f.timer.stop();
    EXPECT_TRUE(true); // No crash
}

TEST_CASE("a window's options: what it shows and allows") {
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice();
    auto &window = f.window;
    const auto root = window._env->core().project().settings().root;
    const auto other = root / "medit-options-test.txt";
    std::ofstream{other} << "other\n";

    window.options({.sidebar = false,
                    .console = false,
                    .statusLine = false,
                    .palette = false,
                    .ownDocument = true,
                    .lockKeymap = true});

    // Kept to its own document
    EXPECT_FALSE(window.open(other));
    EXPECT_EQ(f.text(), "abc\n");
    // No palette, tree or console
    f.key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    EXPECT_EQ(window.popup(), nullptr);
    f.key({Key::F3});
    EXPECT_FALSE(window._sidebar.visible());
    window.showConsole(true);
    EXPECT_FALSE(window._env->showConsole());
    // The keymap stays
    StandardCommands::get().namedCommands.at("switch_vim_mode").f(window._env);
    EXPECT_FALSE(window.isHuman());
    // No status line: the text gets the bottom row too
    auto rows = drawnRows(f);
    EXPECT_FALSE(editing_keys_test::contains(rows, "- normal -"));

    std::filesystem::remove(other);
}

TEST_CASE("Escape leaves an embedded editor with human keys, not vim's") {
    editing_keys_test::Fixture f{"abc\n"};
    auto left = 0;
    f.window.onEscape([&] { ++left; });

    // Vim: Escape in normal mode with nothing pending, again and again
    f.window.keymapOverride("vim");
    f.key({Key::Escape});
    f.key({Key::Escape});
    EXPECT_EQ(left, 0);

    // Human: an Escape with nothing to cancel is meant
    f.window.keymapOverride("human");
    f.key({Key::Escape});
    EXPECT_EQ(left, 1);
}

TEST_CASE("human mode undoes a word at a time") {
    editing_keys_test::Fixture f{"\n"};
    f.window.keymapOverride("human");
    f.type("one two");
    EXPECT_EQ(f.text(), "one two\n");
    f.key({Key::KeyCombination, 'Z', Modifiers::Ctrl});
    EXPECT_EQ(f.text(), "one \n");
    f.key({Key::KeyCombination, 'Z', Modifiers::Ctrl});
    EXPECT_EQ(f.text(), "one\n");
    f.key({Key::KeyCombination, 'Y', Modifiers::Ctrl});
    EXPECT_EQ(f.text(), "one \n");
}

TEST_CASE("the bottom row says how to get vim back, for a while") {
    editing_keys_test::Fixture f{"\n"};
    f.window._humanHintDuration = std::chrono::milliseconds{50};
    f.window.keymapOverride("human");
    auto status = std::string{};
    f.screen.mock_draw_3.nice();
    f.screen.mock_cursorStyle_1.nice();
    f.screen.mock_draw_3.onCall([&](size_t, size_t y, FStringView text) {
        if (y == f.window.height() - 1) {
            status += static_cast<std::string>(FString{text});
        }
    });
    f.window.draw(f.screen);
    EXPECT_NE(status.find("human mode"), std::string::npos);
    EXPECT_NE(status.find("switch vim mode"), std::string::npos);
    std::this_thread::sleep_for(std::chrono::milliseconds{80});
    status.clear();
    f.window.draw(f.screen);
    EXPECT_NE(status.find("human mode"), std::string::npos);
    EXPECT_EQ(status.find("switch vim mode"), std::string::npos);
}

TEST_CASE("help opens the built-in help, read-only") {
    editing_keys_test::Fixture f{"abc\n"};
    f.screen.mock_title_1.nice(); // A new buffer: a new title
    StandardCommands::get().namedCommands.at("help").f(f.window._env);
    auto &editor = *f.window.currentEditor();
    EXPECT_EQ(editor.buffer().text().rfind("# medit help", 0), 0u);
    EXPECT_NE(editor.buffer().text().find("switch vim mode"),
              std::string::npos);
    ASSERT_NE(editor.buffer().file(), nullptr);
    EXPECT_TRUE(editor.buffer().file()->isReadOnly());
}

TEST_CASE("the start screen shows until something changes, then never") {
    editing_keys_test::Fixture f{""};
    f.window.showWelcome();
    auto rows = editing_keys_test::drawnRows(f);
    EXPECT_TRUE(editing_keys_test::contains(rows, "|_| |_| |_|"));
    EXPECT_TRUE(editing_keys_test::contains(rows, "vim mode"));
    EXPECT_TRUE(editing_keys_test::contains(rows, "Switch to human mode"));
    EXPECT_TRUE(editing_keys_test::contains(rows, "Ctrl+P"));
    EXPECT_TRUE(editing_keys_test::contains(rows, "all commands"));

    // A key that changes nothing keeps it; typing removes it.
    f.key({Key::Text, 'l'});
    EXPECT_TRUE(f.window.isWelcomeShown());
    f.type("ihello");
    EXPECT_FALSE(f.window.isWelcomeShown());
    rows = editing_keys_test::drawnRows(f);
    EXPECT_FALSE(editing_keys_test::contains(rows, "all commands"));
    f.type("\x1b"); // Not back when the buffer is empty again.
    f.key({Key::Escape});
    f.type("dd");
    EXPECT_FALSE(f.window.isWelcomeShown());
}

TEST_CASE("the start screen's button switches to human mode and back") {
    editing_keys_test::Fixture f{""};
    f.window.showWelcome();
    editing_keys_test::drawnRows(f); // Places the button.
    // Its middle: found on the row that has it.
    auto rows = editing_keys_test::drawnRows(f);
    auto clicked = false;
    for (auto &[y, row] : rows) {
        if (auto x = row.find("Switch to human mode"); x != std::string::npos) {
            f.window.mouseDown(static_cast<int>(x + 3), static_cast<int>(y));
            clicked = true;
        }
    }
    ASSERT_EQ(clicked, true);
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "human");
    rows = editing_keys_test::drawnRows(f);
    EXPECT_TRUE(editing_keys_test::contains(rows, "Switch to vim mode"));
    EXPECT_TRUE(editing_keys_test::contains(rows, "human mode: typing types"));
}

TEST_CASE("dragging the mouse selects: visual mode in vim, else a selection") {
    editing_keys_test::Fixture f{"hello world\nsecond line\n"};
    f.window.resize(100, 30);
    auto at = [&](size_t x, size_t y) {
        return f.editor.bufferView().cursorToScreen(Position{x, y});
    };
    auto from = at(6, 0);
    auto to = at(4, 1);
    f.window.mouseDown(static_cast<int>(from.x()), static_cast<int>(from.y()));
    f.window.mouseMove(static_cast<int>(to.x()), static_cast<int>(to.y()));
    f.window.mouseUp(static_cast<int>(to.x()), static_cast<int>(to.y()));
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "visual");
    EXPECT_EQ(toString(f.editor.selection()), "world\nsecon");
    f.type("d"); // vim acts on it
    EXPECT_EQ(f.text(), "hello d line\n");

    // A click without moving drops a selection.
    f.type("vl");
    auto click = at(0, 0);
    f.window.mouseDown(static_cast<int>(click.x()),
                       static_cast<int>(click.y()));
    f.window.mouseUp(static_cast<int>(click.x()), static_cast<int>(click.y()));
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "normal");
    EXPECT_TRUE(f.editor.selection().empty());
}

TEST_CASE("dragging selects in human mode too") {
    editing_keys_test::Fixture f{"hello world\n"};
    f.window.keymapOverride("human");
    f.window.resize(100, 30);
    auto from = f.editor.bufferView().cursorToScreen(Position{0, 0});
    auto to = f.editor.bufferView().cursorToScreen(Position{5, 0});
    f.window.mouseDown(static_cast<int>(from.x()), static_cast<int>(from.y()));
    f.window.mouseMove(static_cast<int>(to.x()), static_cast<int>(to.y()));
    f.window.mouseUp(static_cast<int>(to.x()), static_cast<int>(to.y()));
    EXPECT_EQ(static_cast<std::string>(f.editor.mode().name()), "human");
    EXPECT_EQ(toString(f.editor.selection()), "hello");
    f.type("X"); // Typing replaces it
    EXPECT_EQ(f.text(), "X world\n");
    f.type("YZ");
    EXPECT_EQ(f.text(), "XYZ world\n");
}

TEST_CASE("} after text is typed where the cursor is") {
    editing_keys_test::Fixture f{"void f() {\n    int a = 1; \n"};
    f.type("jA}");
    EXPECT_EQ(f.text(), "void f() {\n    int a = 1; }\n");
}

TEST_CASE("} first on its line goes to its {'s indentation") {
    editing_keys_test::Fixture f{"    void f() {\n        \n"};
    f.type("jA}");
    EXPECT_EQ(f.text(), "    void f() {\n    }\n");
}

TEST_CASE("the cursor's position in the bottom row keeps its width") {
    auto text = std::string{};
    for (int i = 0; i < 20; ++i) {
        text += "a line of text that is long enough\n";
    }
    editing_keys_test::Fixture f{text};
    f.window.resize(100, 30);
    auto start = [&] {
        auto rows = editing_keys_test::drawnRows(f);
        auto &bottom = rows[f.window.height() - 1];
        return bottom.rfind('/') == std::string::npos
                   ? std::string::npos
                   : bottom.find_last_not_of(' ', bottom.rfind('/') - 1);
    };
    const auto first = start(); // 1/21, 1
    f.type("9jw");              // Line 10, column 3
    EXPECT_EQ(start(), first);
    f.type("$"); // Column 34
    EXPECT_EQ(start(), first);
}

TEST_CASE("Enter after { adds the } the file lacks, indented") {
    editing_keys_test::Fixture f{"void f() {\n    if (x) \n}\n"};
    f.editor.bufferView().tabWidth(4);
    f.type("jA{");
    f.key({Key::Text, '\n'});
    f.type("y();");
    EXPECT_EQ(f.text(), "void f() {\n    if (x) {\n        y();\n    }\n}\n");
}

TEST_CASE("Enter after { adds no } when the file has it") {
    editing_keys_test::Fixture f{"void f() {\n}\n"};
    f.editor.bufferView().tabWidth(4);
    f.type("A");
    f.key({Key::Text, '\n'});
    f.type("x;");
    EXPECT_EQ(f.text(), "void f() {\n    x;\n}\n");
}

TEST_CASE("Enter between { and } puts the } on its own line") {
    editing_keys_test::Fixture f{"int a[] = {};\n"};
    f.editor.bufferView().tabWidth(2);
    f.type("f}i");
    f.key({Key::Text, '\n'});
    f.type("1");
    EXPECT_EQ(f.text(), "int a[] = {\n  1\n};\n");
}

TEST_CASE("auto_close_brace off: Enter after { only indents") {
    editing_keys_test::Fixture f{"f() \n"};
    struct Reset {
        ~Reset() {
            autoCloseBrace(true);
        }
    } reset;
    autoCloseBrace(false);
    f.editor.bufferView().tabWidth(4);
    f.type("A{");
    f.key({Key::Text, '\n'});
    EXPECT_EQ(f.text(), "f() {\n    \n");
}

TEST_CASE("braces in strings and comments do not count") {
    auto buffer = Buffer{};
    buffer.text(std::string{"x = \"{\";\n// {\nc = '{';\n"});
    EXPECT_FALSE(lacksClosingBrace(buffer, 0));
    buffer.text(std::string{"if (a) {\n  s = \"}\";\n"});
    EXPECT_TRUE(lacksClosingBrace(buffer, 0));
}

TEST_CASE("Enter after { closes it in human mode too") {
    editing_keys_test::Fixture f{"\n"};
    f.window.keymapOverride("human");
    f.editor.bufferView().tabWidth(4);
    f.type("main() {");
    f.key({Key::Text, '\n'});
    f.type("go();");
    EXPECT_EQ(f.text(), "main() {\n    go();\n}\n");
}

TEST_CASE("a buffer is edited after a window showing it is gone") {
    // A user of a shared session quits; the others go on with the buffer.
    editing_keys_test::Fixture f{"one\n"};
    auto buffer = f.editor.buffer().shared_from_this();
    {
        MockScreen otherScreen;
        otherScreen.mock_palette_1.expectNum(1);
        otherScreen.mock_title_1.nice();
        f.screen.mock_title_1.nice();
        MainWindow other{f.core, otherScreen, f.context};
        other.resize(100, 30);
        other.currentEditor()->buffer(buffer);
    }
    insert(Cursor{*buffer, 0, 0}, FString{"still "});
    EXPECT_EQ(buffer->text(), "still one\n");
}

TEST_CASE("another editor's cursor follows edits to the same buffer") {
    editing_keys_test::Fixture f{"one\ntwo\nthree\n"};
    StandardCommands::get().namedCommands.at("split_editor").f(f.window._env);
    ASSERT_EQ(f.window._editors.size(), 2u);
    auto &first = *f.window._editors.at(0);
    auto &second = *f.window._editors.at(1);
    ASSERT_EQ(&first.buffer(), &second.buffer());
    second.cursor(Cursor{second.buffer(), 2, 2}); // On the r of "three"

    // Lines and text added above it and before it on its line.
    first.cursor(Cursor{first.buffer(), 0, 0});
    insert(Cursor{first.buffer(), 0, 0}, FString{"new\n"});
    insert(Cursor{first.buffer(), 0, 3}, FString{"ab"});
    EXPECT_EQ(second.cursor().pos(), (Position{4, 3}));
    EXPECT_EQ(second.buffer().lineAt(3), FString{"abthree"});

    // Its line removed above it: it moves up with the text.
    erase(CursorRange{Cursor{first.buffer(), 0, 0},
                      Cursor{first.buffer(), 0, 1}});
    EXPECT_EQ(second.cursor().pos(), (Position{4, 2}));
}

TEST_SUIT_END
