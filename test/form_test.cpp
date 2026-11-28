#include "main.h"
#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "views/controls/controls.h"
#include "views/commandpalette.h"
#include "views/controls/form.h"
#include "views/popup.h"
#include <memory>
#include <string>

// Uses popup_test::Grid and the window of sidebarfocus_test.cpp, for an
// environment that gives the keys.

namespace form_test {

struct Fixture : sidebar_focus_test::WindowFixture {
    std::shared_ptr<Form> form = std::make_shared<Form>();
    std::shared_ptr<CheckBox> wrap = std::make_shared<CheckBox>(true);
    std::shared_ptr<Choice> movement = std::make_shared<Choice>(
        std::vector<std::string>{"column", "character"});
    std::shared_ptr<NumberField> tabWidth =
        std::make_shared<NumberField>(4, 1, 16);
    std::shared_ptr<TextField> build = std::make_shared<TextField>("make");
    int changes = 0;

    Fixture() {
        form->section(FString{"Editor"});
        form->add(FString{"word_wrap"}, wrap, FString{"Wrap long lines."});
        form->add(FString{"vertical_movement"},
                  movement,
                  FString{"How j and k move."});
        form->add(FString{"tab_width"}, tabWidth, FString{"Columns per tab."});
        form->section(FString{"Build"});
        form->add(FString{"build"}, build, FString{"The build command."});
        for (auto control : {std::static_pointer_cast<Control>(wrap),
                             std::static_pointer_cast<Control>(movement),
                             std::static_pointer_cast<Control>(tabWidth),
                             std::static_pointer_cast<Control>(build)}) {
            control->onChange([this] { ++changes; });
        }
        show();
        // A size of its own, for the drawn rows; the popup sets it again
        // only when it is drawn or resized.
        form->x(0);
        form->y(0);
        form->width(50);
        form->height(10);
    }

    std::shared_ptr<Popup> popup;

    /// The form in a popup, as it is used: the popup's text field is the
    /// window's current editor while it is edited.
    void show() {
        popup = std::make_shared<Popup>(&window, FString{"Settings"});
        popup->content(form);
        window.showPopup(popup);
    }

    /// The key through the window, to the form in the popup.
    void send(KeyEvent event) {
        key(event);
    }

    /// The text of the file behind the popup.
    std::string fileText() {
        return window._editors.front()->buffer().text();
    }

    void type(std::string_view text) {
        for (char c : text) {
            send({Key::Text, c});
        }
    }

    void enter() {
        send({Key::Text, '\n'});
    }

    std::vector<std::string> rows() {
        auto screen = MockScreen{};
        auto grid = popup_test::Grid{50, 10};
        grid.attach(screen);
        form->draw(screen);
        auto ret = std::vector<std::string>{};
        for (size_t y = 0; y < 10; ++y) {
            auto row = grid.row(y);
            while (!row.empty() && row.back() == ' ') {
                row.pop_back();
            }
            ret.push_back(row);
        }
        return ret;
    }
};

} // namespace form_test

TEST_SUIT_BEGIN(Form)

TEST_CASE("a form draws sections, aligned rows and the description") {
    form_test::Fixture f;
    f.form->note(1, FString{"project"});
    f.form->mark(2, FString{"*"});
    const auto rows = f.rows();
    EXPECT_EQ(rows.at(0), " Editor");
    EXPECT_EQ(rows.at(1), "  word_wrap          [x] on                  proje");
    EXPECT_EQ(rows.at(2), "* vertical_movement    column");
    EXPECT_EQ(rows.at(3), "  tab_width          4");
    EXPECT_EQ(rows.at(4), " Build");
    EXPECT_EQ(rows.at(5), "  build              make");
    EXPECT_EQ(rows.at(7),
              std::string{"──────────────────────────────────────"
                          "────────────"});
    EXPECT_EQ(rows.at(8), " Wrap long lines.");
    EXPECT_EQ(rows.at(9), " ↑↓ move  ←→ change  Enter edit  Esc close");
}

TEST_CASE("up and down, j and k move between rows, past the sections") {
    form_test::Fixture f;
    EXPECT_EQ(f.form->current(), 1u);
    EXPECT_TRUE(f.wrap->focused());

    f.send({Key::Text, 'j'});
    EXPECT_EQ(f.form->current(), 2u);
    EXPECT_FALSE(f.wrap->focused());
    EXPECT_TRUE(f.movement->focused());
    f.send({Key::Down});
    f.send({Key::Down}); // Past "Build".
    EXPECT_EQ(f.form->current(), 5u);
    f.send({Key::Down}); // The last row stays.
    EXPECT_EQ(f.form->current(), 5u);

    f.send({Key::Up});
    EXPECT_EQ(f.form->current(), 3u);
    f.send({Key::Home});
    EXPECT_EQ(f.form->current(), 1u);
    f.send({Key::Text, 'k'}); // "Editor" above is not selected.
    EXPECT_EQ(f.form->current(), 1u);
    f.send({Key::End});
    EXPECT_EQ(f.form->current(), 5u);
    EXPECT_EQ(f.changes, 0);
}

TEST_CASE("a check box toggles with space, enter and the arrows") {
    form_test::Fixture f;
    f.send({Key::Space});
    EXPECT_FALSE(f.wrap->value());
    f.send({Key::Text, '\n'});
    EXPECT_TRUE(f.wrap->value());
    f.send({Key::Text, 'h'});
    EXPECT_FALSE(f.wrap->value());
    EXPECT_EQ(f.changes, 3);
    EXPECT_EQ(f.rows().at(1), "  word_wrap          [ ] off");
}

TEST_CASE("a choice steps both ways and around") {
    form_test::Fixture f;
    f.form->current(2);
    EXPECT_EQ(f.rows().at(2), "  vertical_movement  < column >");
    f.send({Key::Right});
    EXPECT_EQ(f.movement->value(), "character");
    f.send({Key::Right});
    EXPECT_EQ(f.movement->value(), "column");
    f.send({Key::Text, 'h'});
    EXPECT_EQ(f.movement->value(), "character");
    EXPECT_EQ(f.changes, 3);
    EXPECT_TRUE(f.movement->value("column"));
    EXPECT_FALSE(f.movement->value("diagonal"));
    EXPECT_EQ(f.movement->value(), "column");
}

TEST_CASE("a number steps within its range and is edited as text") {
    form_test::Fixture f;
    f.form->current(3);
    f.send({Key::Text, 'l'});
    EXPECT_EQ(f.tabWidth->number(), 5u);
    for (int i = 0; i < 10; ++i) {
        f.send({Key::Left});
    }
    EXPECT_EQ(f.tabWidth->number(), 1u); // The minimum.
    EXPECT_EQ(f.changes, 5);

    f.enter();
    EXPECT_TRUE(f.tabWidth->editing());
    f.send({Key::Backspace});
    f.type("12");
    f.enter();
    EXPECT_FALSE(f.tabWidth->editing());
    EXPECT_EQ(f.tabWidth->number(), 12u);

    // Not a number in the range: stays editing, with a message.
    f.enter();
    f.type("0");
    f.enter();
    EXPECT_TRUE(f.tabWidth->editing());
    EXPECT_EQ(f.rows().at(8), " A number from 1 to 16");
    f.send({Key::Escape});
    EXPECT_FALSE(f.tabWidth->editing());
    EXPECT_EQ(f.tabWidth->number(), 12u);
    EXPECT_EQ(f.rows().at(8), " Columns per tab.");
}

TEST_CASE("a text field takes every key while it is edited") {
    form_test::Fixture f;
    f.form->current(5);
    f.rows(); // Drawn before anything is typed, which sizes the controls.
    f.enter();
    f.type(" -j8"); // j is text here, not a move.
    EXPECT_EQ(f.form->current(), 5u);
    EXPECT_EQ(f.build->value(), "make");
    EXPECT_EQ(f.changes, 0);
    EXPECT_EQ(f.fileText(), ""); // Not typed into the file behind.
    // Drawn where the value is, without line numbers.
    EXPECT_EQ(f.rows().at(5), "  build              make -j8");
    f.enter();
    EXPECT_EQ(f.build->value(), "make -j8");
    EXPECT_EQ(f.changes, 1);

    // Escape goes back to the value before.
    f.enter();
    f.type("x");
    f.send({Key::Escape});
    EXPECT_FALSE(f.popup->isClosed());
    EXPECT_EQ(f.build->value(), "make -j8");
    EXPECT_EQ(f.changes, 1);

    // An empty value shows the placeholder.
    f.build->value("");
    EXPECT_EQ(f.rows().at(5), "  build              (none)");
}

TEST_CASE("Escape is left to the popup the form is in") {
    form_test::Fixture f;
    f.window._env->key(KeyEvent{Key::Escape});
    EXPECT_FALSE(f.form->keyPress(f.window._env));

    f.send({Key::Text, 'j'});
    EXPECT_EQ(f.form->current(), 2u);
    f.send({Key::Escape});
    EXPECT_TRUE(f.popup->isClosed());
}

TEST_CASE("Ctrl+W closes the popup, also while a field is edited") {
    const auto ctrlW = KeyEvent{Key::KeyCombination, 'W', Modifiers::Ctrl};
    {
        form_test::Fixture f;
        auto *editor = f.window._editors.front().get();
        auto *buffer = &editor->buffer();
        f.send(ctrlW);
        EXPECT_TRUE(f.popup->isClosed());
        EXPECT_EQ(&editor->buffer(), buffer); // Not closed behind it.
        EXPECT_FALSE(medit::main::shouldQuit);
    }
    {
        form_test::Fixture f;
        f.form->current(5);
        f.rows();
        f.enter();
        f.type("x");
        f.send(ctrlW);
        EXPECT_TRUE(f.popup->isClosed());
        EXPECT_FALSE(medit::main::shouldQuit);
        EXPECT_EQ(f.build->value(), "make"); // The edit is dropped.
    }
}

TEST_CASE("an edited field ignores shortcuts other than text editing") {
    form_test::Fixture f;
    f.form->current(5);
    f.rows();
    f.enter();
    f.send({Key::KeyCombination, 'S', Modifiers::Ctrl}); // Save
    f.send({Key::KeyCombination, 'P', Modifiers::Ctrl}); // The palette
    f.send({Key::Left, {}, Modifiers::Alt});             // Back
    EXPECT_TRUE(f.build->editing());
    EXPECT_FALSE(f.window._commandPalette->visible());
    f.type(" -j8");
    f.enter();
    EXPECT_EQ(f.build->value(), "make -j8");
    EXPECT_FALSE(medit::main::shouldQuit);
}

TEST_CASE("a long form scrolls to the selected row with its section") {
    form_test::Fixture f;
    f.form->height(6); // Three rows and the bottom lines.
    f.send({Key::End});
    auto rows = f.rows();
    EXPECT_EQ(rows.at(0), "  tab_width          4");
    EXPECT_EQ(rows.at(1), " Build");
    EXPECT_EQ(rows.at(2), "  build              make");
    f.send({Key::Home});
    EXPECT_EQ(f.rows().at(0), " Editor");
}

TEST_CASE("a click selects a row and changes the value it is on") {
    form_test::Fixture f;
    EXPECT_TRUE(f.form->mouseDown(3, 2)); // On the label.
    EXPECT_EQ(f.form->current(), 2u);
    EXPECT_EQ(f.movement->value(), "column");
    f.rows();                              // Places the controls.
    EXPECT_TRUE(f.form->mouseDown(22, 1)); // On the check box.
    EXPECT_EQ(f.form->current(), 1u);
    EXPECT_FALSE(f.wrap->value());
    EXPECT_FALSE(f.form->mouseDown(3, 0)); // A section title.
}

TEST_SUIT_END
