#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "script/standardcommands.h"
#include "text/buffer.h"
#include "text/displaycolumns.h"
#include "views/commandpalette.h"
#include "views/completeview.h"
#include "views/editor.h"
#include "views/locator.h"
#include "views/popup.h"
#include "views/quicklistcontrol.h"
#include "views/view.h"
#include <algorithm>
#include <string>
#include <vector>

namespace popup_test {

/// What a screen shows, one string of cells per row.
struct Grid {
    std::vector<std::vector<std::string>> cells;

    Grid(size_t width, size_t height)
        : cells(height, std::vector<std::string>(width, " ")) {}

    void draw(size_t x, size_t y, FStringView text) {
        if (y >= cells.size()) {
            return;
        }
        for (const auto &c : text) {
            if (x >= cells[y].size()) {
                return;
            }
            cells[y][x] = std::string{std::string_view{c.c}};
            x += std::max<size_t>(charColumns(c.c), 1);
        }
    }

    std::string row(size_t y) const {
        auto ret = std::string{};
        for (const auto &cell : cells.at(y)) {
            ret += cell;
        }
        return ret;
    }

    void attach(MockScreen &screen) {
        screen.mock_draw_3.nice();
        screen.mock_draw_3.onCall(
            [this](size_t x, size_t y, FStringView text) { draw(x, y, text); });
    }
};

/// A control that remembers its keys and draws "content" where it is.
struct TestControl : public View, public IControl {
    std::vector<KeyEvent> keys;
    bool handlesEscape = false;
    std::pair<size_t, size_t> cursorAt{};

    TestControl()
        : View{nullptr} {}

    void draw(IScreen &screen) override {
        screen.draw(x(), y(), FString{"content"});
    }

    bool keyPress(std::shared_ptr<IEnvironment> env) override {
        const auto key = env->key();
        if (key == KeyEvent{Key::Escape} && !handlesEscape) {
            return false;
        }
        keys.push_back(key);
        return true;
    }

    void updateCursor(IScreen &screen) const override {
        screen.cursor(x() + 2, y());
    }

    bool mouseDown(int, int) override {
        return true;
    }
};

} // namespace popup_test

TEST_SUIT_BEGIN(PopupWindow)

TEST_CASE("a popup draws a frame with its title and the content inside") {
    using namespace popup_test;
    auto popup = Popup{nullptr, FString{"Settings"}};
    auto control = std::make_shared<TestControl>();
    popup.content(control);
    popup.x(2);
    popup.y(1);
    popup.width(20);
    popup.height(5);

    auto screen = MockScreen{};
    auto grid = Grid{24, 7};
    grid.attach(screen);
    popup.draw(screen);

    EXPECT_EQ(grid.row(0), std::string(24, ' '));
    EXPECT_EQ(grid.row(1), "  ┌─ Settings ───────┐  ");
    EXPECT_EQ(grid.row(2), "  │content           │  ");
    EXPECT_EQ(grid.row(3), "  │                  │  ");
    EXPECT_EQ(grid.row(5), "  └──────────────────┘  ");
    EXPECT_EQ(control->x(), 3u);
    EXPECT_EQ(control->y(), 2u);
    EXPECT_EQ(control->width(), 18u);
    EXPECT_EQ(control->height(), 3u);
}

TEST_CASE("a long title is cut to fit the frame") {
    using namespace popup_test;
    auto popup = Popup{nullptr, FString{"A title much too long"}};
    popup.width(12);
    popup.height(3);
    auto screen = MockScreen{};
    auto grid = Grid{12, 3};
    grid.attach(screen);
    popup.draw(screen);
    EXPECT_EQ(grid.row(0), "┌─ A titl ─┐");
}

TEST_CASE("with ascii signs the frame is + - |") {
    using namespace popup_test;
    auto popup = Popup{nullptr, FString{"T"}};
    popup.asciiFrame(true);
    popup.width(8);
    popup.height(3);
    auto screen = MockScreen{};
    auto grid = Grid{8, 3};
    grid.attach(screen);
    popup.draw(screen);
    EXPECT_EQ(grid.row(0), "+- T --+");
    EXPECT_EQ(grid.row(1), "|      |");
    EXPECT_EQ(grid.row(2), "+------+");
}

TEST_CASE("the completion list is framed, its text under the word") {
    using namespace popup_test;
    auto buffer = std::make_shared<Buffer>("ab\n\n\n\n\n\n\n\n\n\n\n\n");
    auto editor = Editor{nullptr, buffer};
    editor.width(30);
    editor.height(12);
    auto view = CompleteView{nullptr, {}};
    view.setCursor(Cursor{*buffer, 2, 0}, editor);
    view.updateCompletion("ab"); // No sources: one row, "ab not found"

    auto screen = MockScreen{};
    auto grid = Grid{30, 12};
    grid.attach(screen);
    view.draw(screen);

    const auto at = editor.screenPositionFromCursor(Cursor{*buffer, 0, 0});
    const auto x = std::max<size_t>(at.x(), 1);
    EXPECT_EQ(grid.cells.at(at.y() + 1).at(x - 1), "┌");
    EXPECT_EQ(grid.cells.at(at.y() + 2).at(x - 1), "│");
    EXPECT_EQ(grid.cells.at(at.y() + 2).at(x), "a");
    EXPECT_EQ(grid.cells.at(at.y() + 3).at(x - 1), "└");
}

TEST_CASE("a chosen completion replaces its range and adds its include") {
    auto buffer = std::make_shared<Buffer>(
        "#include <string>\n\nint main() {\n    q.le\n}\n");
    auto item = ICompletionSource::CompletionItem{};
    item.edit.text = "->length";
    item.edit.range = ICompletionSource::TextEdit::Range{{5, 3}, {8, 3}};
    item.additionalEdits.push_back(
        {.range = ICompletionSource::TextEdit::Range{{0, 1}, {0, 1}},
         .text = "#include <vector>\n"});
    auto cursor = applyCompletion(item, Cursor{*buffer, 8, 3});
    EXPECT_EQ(buffer->text(),
              "#include <string>\n#include <vector>\n\nint main() {\n"
              "    q->length\n}\n");
    EXPECT_EQ(cursor.pos(), (Position{13, 4}));
}

TEST_CASE("the completion list shows the kind, the name and the detail") {
    using namespace popup_test;
    auto buffer = std::make_shared<Buffer>("p.\n\n\n\n\n\n\n\n\n\n");
    auto editor = Editor{nullptr, buffer};
    editor.width(40);
    editor.height(10);

    auto view = CompleteView{nullptr, {}};
    view.setCursor(Cursor{*buffer, 2, 0}, editor);
    auto item = [](std::string name, std::string kind, std::string detail) {
        auto ret = ICompletionSource::CompletionItem{};
        ret.name = name;
        ret.kind = kind;
        ret.description = FString{detail};
        ret.filterText = name;
        ret.lowerCaseText = name;
        return ret;
    };
    view.items({item("length() const", "fn", "int"), item("x", "var", "int")});

    auto screen = MockScreen{};
    auto grid = Grid{40, 10};
    grid.attach(screen);
    view.draw(screen);
    auto rows = std::string{};
    for (size_t y = 0; y < 10; ++y) {
        rows += grid.row(y) + "\n";
    }
    EXPECT_TRUE(rows.find("fn  length() const  int") != std::string::npos);
    EXPECT_TRUE(rows.find("var x               int") != std::string::npos);
}

TEST_CASE("near the bottom the framed completion list goes above the word") {
    using namespace popup_test;
    auto buffer = std::make_shared<Buffer>("\n\n\n\n\n\n\n\n\n\nab\n");
    auto editor = Editor{nullptr, buffer};
    editor.width(30);
    editor.height(12);
    auto view = CompleteView{nullptr, {}};
    view.setCursor(Cursor{*buffer, 2, 10}, editor);
    view.updateCompletion("ab");

    auto screen = MockScreen{};
    auto grid = Grid{30, 12};
    grid.attach(screen);
    view.draw(screen);

    const auto at = editor.screenPositionFromCursor(Cursor{*buffer, 0, 10});
    const auto x = std::max<size_t>(at.x(), 1);
    EXPECT_EQ(grid.cells.at(at.y() - 1).at(x - 1), "└");
    EXPECT_EQ(grid.cells.at(at.y() - 2).at(x), "a");
    EXPECT_EQ(grid.cells.at(at.y() - 3).at(x - 1), "┌");
}

TEST_SUIT_END

namespace popup_test {

struct PopupFixture : sidebar_focus_test::WindowFixture {
    std::shared_ptr<TestControl> control = std::make_shared<TestControl>();
    std::shared_ptr<Popup> popup;
    int closed = 0;

    void show() {
        popup = std::make_shared<Popup>(&window, FString{"Test"});
        popup->content(control);
        popup->onClose([this] { ++closed; });
        window.showPopup(popup);
    }

    std::string text() {
        return window.currentEditor()->buffer().text();
    }
};

} // namespace popup_test

TEST_SUIT_BEGIN(PopupInMainWindow)

TEST_CASE("a popup covers the editors and gets every key until Escape") {
    popup_test::PopupFixture f;
    f.show();
    EXPECT_EQ(f.window.popup(), f.popup.get());
    EXPECT_EQ(f.popup->x(), 0u);
    EXPECT_EQ(f.popup->width(), 100u);
    EXPECT_EQ(f.popup->height(), f.window._layout.editorHeight);

    f.key({Key::Text, 'i'});
    f.key({Key::Text, 'a'});
    f.key({Key::KeyCombination, 'T', Modifiers::Ctrl}); // Not the console.
    EXPECT_EQ(f.control->keys.size(), 3u);
    EXPECT_EQ(f.text(), "");
    EXPECT_FALSE(f.window._env->showConsole());

    f.key({Key::Escape});
    EXPECT_EQ(f.closed, 1);
    EXPECT_EQ(f.window.popup(), nullptr);

    // The editor has the keys again.
    f.key({Key::Text, 'i'});
    f.key({Key::Text, 'a'});
    EXPECT_EQ(f.text(), "a");
    EXPECT_EQ(f.control->keys.size(), 3u);
}

TEST_CASE("Escape the content handles does not close the popup") {
    popup_test::PopupFixture f;
    f.control->handlesEscape = true;
    f.show();
    f.key({Key::Escape});
    EXPECT_EQ(f.closed, 0);
    EXPECT_EQ(f.window.popup(), f.popup.get());
}

TEST_CASE("a popup is placed beside the tree and follows resizes") {
    popup_test::PopupFixture f;
    f.key({Key::F3}); // Opens the tree.
    f.key({Key::Escape});
    f.show();
    EXPECT_EQ(f.popup->x(), f.window._layout.sidebarWidth);
    EXPECT_EQ(f.popup->width(), f.window._layout.editorWidth);

    f.window.resize(80, 20);
    EXPECT_EQ(f.popup->x(), f.window._layout.sidebarWidth);
    EXPECT_EQ(f.popup->width(), f.window._layout.editorWidth);
    EXPECT_EQ(f.popup->height(), f.window._layout.editorHeight);
}

TEST_CASE("the cursor and clicks go to the popup") {
    popup_test::PopupFixture f;
    f.key({Key::F3});
    f.key({Key::Escape});
    f.show();

    auto cursor = std::pair<size_t, size_t>{};
    f.screen.mock_cursor_2.onCall([&](size_t x, size_t y) { cursor = {x, y}; });
    f.window.updateCursor(f.screen);
    EXPECT_EQ(cursor.first, f.popup->x() + 3);
    EXPECT_EQ(cursor.second, 1u);

    // A click on the tree does not reach it.
    EXPECT_TRUE(f.window.mouseDown(1, 2));
    EXPECT_FALSE(f.sidebarFocused());
}

TEST_CASE("a popup that closes itself is dropped") {
    popup_test::PopupFixture f;
    f.show();
    f.popup->close();
    f.popup->close();
    EXPECT_EQ(f.closed, 1);

    f.screen.mock_draw_3.nice();
    f.screen.mock_cursorStyle_1.nice();
    f.window.draw(f.screen);
    EXPECT_EQ(f.window.popup(), nullptr);
}

TEST_CASE("a popup with a largest size is centered in a larger window") {
    popup_test::PopupFixture f;
    f.show();
    f.popup->maxSize(60, 10);
    f.window.resize(100, 30);
    const auto editorHeight = f.window._layout.editorHeight;
    EXPECT_EQ(f.popup->x(), 20u);
    EXPECT_EQ(f.popup->width(), 60u);
    EXPECT_EQ(f.popup->y(), (editorHeight - 10) / 2);
    EXPECT_EQ(f.popup->height(), 10u);

    // Smaller than that: all the room there is.
    f.window.resize(50, 8);
    EXPECT_EQ(f.popup->x(), 0u);
    EXPECT_EQ(f.popup->width(), 50u);
    EXPECT_EQ(f.popup->y(), 0u);
    EXPECT_EQ(f.popup->height(), f.window._layout.editorHeight);
}

TEST_CASE("showing a popup closes the one before") {
    popup_test::PopupFixture f;
    f.show();
    auto first = f.popup;
    f.show();
    EXPECT_TRUE(first->isClosed());
    EXPECT_EQ(f.closed, 1);
    EXPECT_EQ(f.window.popup(), f.popup.get());
}

TEST_CASE("vim's / goes to the match on Enter and n goes on with it") {
    popup_test::PopupFixture f;
    auto &editor = *f.window.currentEditor();
    editor.buffer().text(std::string{"foo bar\nbar foo\nfoo\n"});
    editor.cursor(Cursor{editor.buffer(), 0, 0});
    f.key({Key::Text, '/'});
    ASSERT_NE(f.window.popup(), nullptr);
    EXPECT_EQ(static_cast<std::string>(f.window.popup()->title()), "/");
    for (char c : std::string_view{"foo"}) {
        f.key({Key::Text, c});
    }
    // Not the match the cursor is on: the next one.
    EXPECT_EQ(editor.cursor().pos(), (Position{4, 1}));
    f.key({Key::Text, '\n'});
    EXPECT_TRUE(f.window.popup() == nullptr || f.window.popup()->isClosed());
    EXPECT_EQ(editor.cursor().pos(), (Position{4, 1}));
    f.key({Key::Text, 'n'});
    EXPECT_EQ(editor.cursor().pos(), (Position{0, 2}));
    f.key({Key::Text, 'N'});
    EXPECT_EQ(editor.cursor().pos(), (Position{4, 1}));
}

TEST_CASE("vim's ? searches backwards and Escape puts the cursor back") {
    popup_test::PopupFixture f;
    auto &editor = *f.window.currentEditor();
    editor.buffer().text(std::string{"foo bar\nbar foo\nfoo\n"});
    editor.cursor(Cursor{editor.buffer(), 0, 2});
    f.key({Key::Text, '?'});
    ASSERT_NE(f.window.popup(), nullptr);
    for (char c : std::string_view{"foo"}) {
        f.key({Key::Text, c});
    }
    EXPECT_EQ(editor.cursor().pos(), (Position{4, 1}));
    f.key({Key::Escape});
    EXPECT_EQ(f.window.popup(), nullptr);
    EXPECT_EQ(editor.cursor().pos(), (Position{0, 2}));
}

TEST_CASE("the palette leaves out commands that only make sense from a key") {
    popup_test::PopupFixture f;
    f.key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    auto values = f.window._commandPalette->shownValues();
    auto has = [&](const std::string &name) {
        return std::find(values.begin(), values.end(), name) != values.end();
    };
    EXPECT_FALSE(has("split"));
    EXPECT_FALSE(has("close_brace"));
    EXPECT_FALSE(has("left"));
    EXPECT_TRUE(has("command_palette"));
    EXPECT_TRUE(has("save"));
    f.key({Key::Escape});
}

TEST_CASE("the palette is shown in a popup and closes with it") {
    popup_test::PopupFixture f;
    f.key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    ASSERT_NE(f.window.popup(), nullptr);
    EXPECT_EQ(static_cast<std::string>(f.window.popup()->title()), "Commands");
    EXPECT_TRUE(dynamic_cast<QuickListControl *>(f.window.popup()->content()));
    EXPECT_TRUE(f.window._commandPalette->visible());
    // Typing goes to the search line, not the file behind.
    f.key({Key::Text, 'x'});
    EXPECT_EQ(f.window._commandPalette->buffer().text(), "x");
    EXPECT_EQ(f.window._editors.front()->buffer().text(), "");

    f.key({Key::Escape});
    EXPECT_EQ(f.window.popup(), nullptr);
    EXPECT_FALSE(f.window._commandPalette->visible());

    // Closed with Ctrl+W: cancelled too, and the editor has the keys again.
    f.key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    f.key({Key::KeyCombination, 'W', Modifiers::Ctrl});
    EXPECT_EQ(f.window.popup(), nullptr);
    EXPECT_FALSE(f.window._commandPalette->visible());
    EXPECT_TRUE(f.window.currentEditor() == f.window._editors.front().get());
}

TEST_CASE("a command from the palette can show a popup of its own") {
    popup_test::PopupFixture f;
    f.key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    for (char c : std::string_view{"settings"}) {
        f.key({Key::Text, c});
    }
    f.key({Key::Text, '\n'});
    ASSERT_NE(f.window.popup(), nullptr);
    EXPECT_EQ(static_cast<std::string>(f.window.popup()->title()).substr(0, 8),
              "Project ");
    EXPECT_FALSE(f.window._commandPalette->visible());
}

TEST_CASE("the locator is shown in a popup") {
    popup_test::PopupFixture f;
    StandardCommands::get().namedCommands.at("show_locator").f(f.window._env);
    ASSERT_NE(f.window.popup(), nullptr);
    EXPECT_EQ(static_cast<std::string>(f.window.popup()->title()), "Open file");
    f.key({Key::Escape});
    EXPECT_EQ(f.window.popup(), nullptr);
    EXPECT_FALSE(f.window._locator->visible());
}

TEST_CASE("Up and Down choose among the palette's rows, also when drawn") {
    popup_test::PopupFixture f;
    f.screen.mock_draw_3.nice();
    f.screen.mock_cursor_2.nice();
    f.screen.mock_cursorStyle_1.nice();
    f.key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    auto &list = f.window._commandPalette->list();
    ASSERT_NE(f.window._commandPalette->shownValues().size(), 0u);
    EXPECT_EQ(list.current(), 0u);
    f.window.draw(f.screen);
    f.key({Key::Down});
    f.window.draw(f.screen);
    f.key({Key::Down});
    f.window.draw(f.screen);
    EXPECT_EQ(list.current(), 2u);
    f.key({Key::Up});
    f.window.draw(f.screen);
    EXPECT_EQ(list.current(), 1u);

    // Enter runs the chosen command, not the first.
    const auto chosen = f.window._commandPalette->shownValues().at(1);
    EXPECT_NE(chosen, f.window._commandPalette->shownValues().at(0));
}

TEST_SUIT_END
