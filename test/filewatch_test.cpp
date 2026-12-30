#include "core/coreenvironment.h"
#include "core/files.h"
#include "core/icommandrunner.h"
#include "core/jobqueue.h"
#include "core/meditlog.h"
#include "core/timer.h"
#include "files/config.h"
#include "files/ifilesystem.h"
#include "files/project.h"
#include "main.h"
#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "modes/imode.h"
#include "plugin/build.h"
#include "plugin/run.h"
#include "script/findinproject.h"
#include "script/gitdiff.h"
#include "script/gitlog.h"
#include "script/searchresults.h"
#include "script/standardcommands.h"
#include "syntax/ihighlight.h"
#include "text/buffer.h"
#include "text/changes.h"
#include "text/cursorops.h"
#include "views/commandpalette.h"
#include "views/editor.h"
#include "views/findbar.h"
#include "views/locator.h"
#include "views/mainwindow.h"
#include "views/settingswindow.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <json/json.h>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

// Integration tests with the real watcher, a temporary directory and bounded
// waits.
namespace file_watch_test {

std::filesystem::path temporaryDirectory(const char *name) {
    auto pattern = (std::filesystem::temp_directory_path() / name).string();
    if (!mkdtemp(pattern.data())) {
        throw std::runtime_error("Cannot create temporary directory");
    }
    return std::filesystem::canonical(pattern);
}

/// CoreEnvironment keeps FIFOs and history under HOME.
struct TemporaryHome {
    std::optional<std::string> previous;
    std::filesystem::path path = temporaryDirectory("medit-watch-home-XXXXXX");

    TemporaryHome() {
        if (const auto *home = std::getenv("HOME")) {
            previous = home;
        }
        setenv("HOME", path.c_str(), 1);
    }

    ~TemporaryHome() {
        if (previous) {
            setenv("HOME", previous->c_str(), 1);
        }
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void write(const std::filesystem::path &path, const std::string &content) {
    std::ofstream{path, std::ios::binary} << content;
}

std::string read(const std::filesystem::path &path) {
    auto file = std::ifstream{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, {}};
}

/// A project directory with a settings file, so that it is the project root
/// (without one, the root would be empty and paths relative to the working
/// directory).
std::filesystem::path projectDirectory() {
    auto path = temporaryDirectory("medit-watch-project-XXXXXX");
    write(path / ".medit.json", "{}");
    return path;
}

struct Fixture {
    TemporaryHome home;
    std::filesystem::path project = projectDirectory();
    JobQueue jobs;
    JobQueue gui;
    Timer timer;
    ThreadContext context{jobs, gui, timer};
    CoreEnvironment core{context, project};

    Fixture() {
        if (core.project().settings().root != project) {
            throw std::runtime_error("the test project is not the root");
        }
        std::filesystem::create_directory(project / "sub");
        timer.start();
        unsubscribeToLog();
    }

    ~Fixture() {
        core.files().stopWatching();
        core.project().stopWatching();
        timer.stop();
        std::error_code error;
        std::filesystem::remove_all(project, error);
    }

    /// Runs the queues on this thread until `done` or about three seconds.
    bool runUntil(const std::function<bool()> &done) {
        using namespace std::chrono_literals;
        for (int i = 0; i < 300; ++i) {
            jobs.work(false);
            gui.work(false);
            if (done()) {
                return true;
            }
            std::this_thread::sleep_for(10ms);
        }
        return false;
    }

    /// Runs the queues for a while, for checking that nothing happens.
    void runFor(std::chrono::milliseconds duration) {
        const auto end = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < end) {
            jobs.work(false);
            gui.work(false);
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }
};

} // namespace file_watch_test

TEST_SUIT_BEGIN(FileWatch)

TEST_CASE("an unchanged buffer follows its file, also in a subdirectory") {
    file_watch_test::Fixture f;
    const auto path = f.project / "sub" / "a.txt";
    file_watch_test::write(path, "1\n2\n");
    auto buffer = f.core.files().open(path);
    ASSERT_EQ(buffer->text(), "1\n2\n");

    file_watch_test::write(path, "1\ntwo\n");
    EXPECT_TRUE(f.runUntil([&] { return buffer->text() == "1\ntwo\n"; }));
    EXPECT_FALSE(buffer->isChanged());

    // Saved by writing a new file and renaming it over the old one.
    file_watch_test::write(f.project / "sub" / "a.txt.tmp", "renamed\n");
    std::filesystem::rename(f.project / "sub" / "a.txt.tmp", path);
    EXPECT_TRUE(f.runUntil([&] { return buffer->text() == "renamed\n"; }));
}

TEST_CASE("a buffer reloaded from disk gets new colors") {
    struct CountingHighlight : public IHighlight {
        std::atomic<int> calls = 0;
        std::string text;
        bool highlight(Buffer &buffer) override {
            ++calls;
            text = buffer.text();
            return true;
        }
        int priority() override {
            return 0;
        }
    };
    file_watch_test::Fixture f;
    auto highlight = std::make_shared<CountingHighlight>();
    f.core.plugins().get<IHighlight>().push_back(highlight);
    const auto path = f.project / "a.txt";
    file_watch_test::write(path, "1\n");
    auto buffer = f.core.files().open(path);
    buffer->isColorsOld(false); // As after opening

    file_watch_test::write(path, "changed\n");
    EXPECT_TRUE(f.runUntil([&] { return buffer->text() == "changed\n"; }));
    // Without a key typed: highlighted after the usual second.
    EXPECT_TRUE(f.runUntil([&] { return highlight->text == "changed\n"; }));
    EXPECT_FALSE(buffer->isColorsOld());
}

TEST_CASE("unsaved changes are never replaced by a change on disk") {
    file_watch_test::Fixture f;
    const auto path = f.project / "a.txt";
    file_watch_test::write(path, "1\n2\n");
    auto buffer = f.core.files().open(path);
    insert(Cursor{*buffer, 0, 0}, FString{"mine "});

    file_watch_test::write(path, "1\ntheirs\n");
    EXPECT_TRUE(f.runUntil(
        [&] { return buffer->diskState() == DiskState::ChangedOnDisk; }));
    ASSERT_EQ(buffer->text(), "mine 1\n2\n");
}

TEST_CASE("typing right after saving is kept") {
    // The change event of our own save arrives after the save; it must not
    // reload the file over what was typed since.
    file_watch_test::Fixture f;
    const auto path = f.project / "a.txt";
    file_watch_test::write(path, "1\n");
    auto buffer = f.core.files().open(path);
    insert(Cursor{*buffer, 0, 0}, FString{"a"});
    EXPECT_TRUE(buffer->save());
    insert(Cursor{*buffer, 0, 0}, FString{"b"});

    f.runFor(std::chrono::milliseconds{400});
    ASSERT_EQ(buffer->text(), "ba1\n");
    EXPECT_TRUE(buffer->diskState() == DiskState::InSync);
    EXPECT_TRUE(buffer->isChanged());
}

TEST_CASE("a file deleted on disk is closed unless it has unsaved changes") {
    file_watch_test::Fixture f;
    const auto kept = f.project / "kept.txt";
    const auto closed = f.project / "closed.txt";
    file_watch_test::write(kept, "1\n");
    file_watch_test::write(closed, "1\n");
    auto keptBuffer = f.core.files().open(kept);
    auto closedBuffer = f.core.files().open(closed);
    insert(Cursor{*keptBuffer, 0, 0}, FString{"mine "});

    auto closedEvents = 0;
    f.core.files().subscribeToBufferEvents(
        [&](BufferEvent event) {
            if (event.type == BufferEvent::Close &&
                event.buffer == closedBuffer) {
                ++closedEvents;
            }
        },
        nullptr,
        &closedEvents);

    std::filesystem::remove(kept);
    std::filesystem::remove(closed);
    EXPECT_TRUE(f.runUntil([&] {
        return !f.core.files().find(closed) &&
               keptBuffer->diskState() == DiskState::DeletedOnDisk;
    }));
    ASSERT_EQ(closedEvents, 1);
    EXPECT_TRUE(f.core.files().find(kept) == keptBuffer);
    ASSERT_EQ(keptBuffer->text(), "mine 1\n");
    f.core.files().unsubscribeToBufferEvents(&closedEvents);
}

TEST_CASE("a closed buffer is no longer shown") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice(); // The title follows the buffer.
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    const auto first = f.project / "first.txt";
    const auto second = f.project / "second.txt";
    file_watch_test::write(first, "first\n");
    file_watch_test::write(second, "second\n");
    window.open(first);
    window.open(second);
    auto *editor = window.currentEditor();
    ASSERT_EQ(editor->buffer().text(), "second\n");

    f.core.files().close(f.core.files().find(second));
    // Back to the buffer shown before.
    ASSERT_EQ(editor->buffer().text(), "first\n");

    f.core.files().close(f.core.files().find(first));
    // Nothing shown before that: an empty buffer.
    ASSERT_EQ(editor->buffer().text(), "");
    EXPECT_FALSE(editor->buffer().file());
}

TEST_CASE("a renamed file keeps its buffer, and the new path is watched") {
    file_watch_test::Fixture f;
    auto &files = f.core.files();
    auto &project = f.core.project();
    const auto from = f.project / "old.txt";
    const auto to = f.project / "sub" / "new.txt";
    file_watch_test::write(from, "1\n");
    project.refreshNow();
    auto buffer = files.open(from);
    insert(Cursor{*buffer, 0, 0}, FString{"mine "}); // Unsaved, and kept.

    // Relative to the file's directory.
    ASSERT_EQ(files.rename(from, "sub/new.txt"), "");
    EXPECT_TRUE(buffer->file()->path() == to);
    EXPECT_TRUE(files.find(to) == buffer);
    EXPECT_FALSE(files.find(from));
    EXPECT_FALSE(std::filesystem::exists(from));
    auto listed = [&project](const std::filesystem::path &path) {
        auto &list = project.files();
        return std::find(list.begin(), list.end(), path) != list.end();
    };
    EXPECT_TRUE(f.runUntil([&] { return listed(to) && !listed(from); }));

    // The old path disappearing did not count as a deletion.
    f.runFor(std::chrono::milliseconds{300});
    EXPECT_TRUE(files.find(to) == buffer);
    EXPECT_TRUE(buffer->diskState() == DiskState::InSync);
    ASSERT_EQ(buffer->text(), "mine 1\n");
    EXPECT_TRUE(buffer->isChanged());

    // Saving writes the new path, which is then followed.
    buffer->save();
    ASSERT_EQ(*localFileSystem().read(to), "mine 1\n");
    file_watch_test::write(to, "theirs\n");
    EXPECT_TRUE(f.runUntil([&] { return buffer->text() == "theirs\n"; }));
}

TEST_CASE("removing a file deletes it and closes its buffer") {
    file_watch_test::Fixture f;
    auto &files = f.core.files();
    const auto path = f.project / "gone.txt";
    file_watch_test::write(path, "1\n");
    auto buffer = files.open(path);
    insert(Cursor{*buffer, 0, 0}, FString{"unsaved "});
    auto closed = false;
    files.subscribeToBufferEvents(
        [&](const auto &event) {
            if (event.type == BufferEvent::Close && event.buffer == buffer) {
                closed = true;
            }
        },
        nullptr,
        &closed);

    ASSERT_EQ(files.remove(path), "");
    EXPECT_FALSE(std::filesystem::exists(path));
    EXPECT_FALSE(files.find(path));
    EXPECT_TRUE(closed);
    files.unsubscribeToBufferEvents(&closed);

    EXPECT_NE(files.remove(path), "");              // Not there any more.
    EXPECT_NE(files.remove(f.project / "sub"), ""); // A directory.
    EXPECT_TRUE(std::filesystem::is_directory(f.project / "sub"));
}

TEST_CASE("changes leave an open file changed and save one they open") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    const auto open = f.project / "open.txt";
    const auto closed = f.project / "closed.txt";
    file_watch_test::write(open, "q.x\n");
    file_watch_test::write(closed, "q.y\n");
    ASSERT_EQ(window.open(open), true);

    auto changes = Changes{};
    changes["open.txt"].changes.push_back({{1, 0}, {2, 0}, "->"});
    changes["closed.txt"].changes.push_back({{1, 0}, {2, 0}, "->"});
    changes.apply(*window._env);

    // The open one as any edit: changed, not saved (undo is whole)
    auto buffer = f.core.files().find(open);
    ASSERT_TRUE(buffer != nullptr);
    EXPECT_EQ(buffer->text(), "q->x\n");
    EXPECT_TRUE(buffer->isChanged());
    EXPECT_EQ(file_watch_test::read(open), "q.x\n");
    // The one it opened: saved, not left changed out of sight
    EXPECT_EQ(file_watch_test::read(closed), "q->y\n");
}

TEST_CASE("remove_file asks first, for the editor's or the tree's file") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    const auto a = f.project / "a.txt";
    const auto b = f.project / "b.txt";
    file_watch_test::write(a, "a\n");
    file_watch_test::write(b, "b\n");
    f.core.project().refreshNow();
    window.updateSidebarFiles();
    ASSERT_EQ(window.open(a), true);
    auto *editor = window.currentEditor();

    // The current editor's file; n keeps it.
    StandardCommands::get().namedCommands.at("remove_file").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    key({Key::Text, 'n'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_TRUE(std::filesystem::exists(a));
    StandardCommands::get().namedCommands.at("remove_file").f(window._env);
    key({Key::Escape}); // Also no.
    EXPECT_TRUE(std::filesystem::exists(a));

    StandardCommands::get().namedCommands.at("remove_file").f(window._env);
    key({Key::Text, 'y'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_FALSE(std::filesystem::exists(a));
    EXPECT_FALSE(editor->file() && editor->file()->path() == a);
    EXPECT_TRUE(std::filesystem::exists(b));

    // Delete in the tree: the selected file there.
    EXPECT_TRUE(f.runUntil([&] {
        window.updateSidebarFiles();
        const auto &entries = window._sidebar.entries();
        return std::none_of(entries.begin(), entries.end(), [&](auto &e) {
            return e.path == a;
        });
    }));
    key({Key::F6});
    const auto treeFocused = window._inputFocus == &window._sidebar;
    ASSERT_EQ(treeFocused, true);
    const auto &entries = window._sidebar.entries();
    while (window._sidebar.current() < entries.size() &&
           entries.at(window._sidebar.current()).path != b) {
        key({Key::Down});
    }
    ASSERT_EQ(entries.at(window._sidebar.current()).path, b);
    key({Key::Delete});
    ASSERT_NE(window.popup(), nullptr);
    key({Key::Text, 'y'});
    EXPECT_FALSE(std::filesystem::exists(b));
}

TEST_CASE("renaming refuses to replace files and names the problem") {
    file_watch_test::Fixture f;
    auto &files = f.core.files();
    const auto a = f.project / "a.txt";
    const auto b = f.project / "b.txt";
    file_watch_test::write(a, "a\n");
    file_watch_test::write(b, "b\n");
    auto buffer = files.open(a);

    EXPECT_TRUE(files.rename(a, b).find("already exists") != std::string::npos);
    EXPECT_TRUE(
        files.rename(a, f.project / "missing" / "c.txt").find("no directory") !=
        std::string::npos);
    EXPECT_FALSE(files.rename(a, "").empty());
    ASSERT_EQ(*localFileSystem().read(b), "b\n");
    EXPECT_TRUE(buffer->file()->path() == a);
    ASSERT_EQ(files.rename(a, a), ""); // Nothing to do.

    // A file that is not open is renamed on disk only.
    ASSERT_EQ(files.rename(b, "c.txt"), "");
    EXPECT_FALSE(std::filesystem::exists(b));
    ASSERT_EQ(*localFileSystem().read(f.project / "c.txt"), "b\n");
    EXPECT_FALSE(files.find(f.project / "c.txt"));
}

TEST_CASE("the window title follows a renamed buffer") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    auto titles = std::vector<std::string>{};
    screen.mock_title_1.nice();
    screen.mock_title_1.onCall(
        [&titles](std::string title) { titles.push_back(title); });
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    const auto path = f.project / "a.txt";
    file_watch_test::write(path, "a\n");
    window.open(path);
    ASSERT_EQ(f.core.files().rename(path, "b.txt"), "");
    ASSERT_EQ(titles.back(), "b.txt - medit");
}

TEST_CASE("opening a file again notices a change the watcher missed") {
    file_watch_test::Fixture f;
    const auto path = f.project / "a.txt";
    file_watch_test::write(path, "1\n");
    auto buffer = f.core.files().open(path);
    f.core.files().stopWatching(); // As on a platform without a watcher.

    file_watch_test::write(path, "one\n");
    f.runFor(std::chrono::milliseconds{300});
    ASSERT_EQ(buffer->text(), "1\n");

    EXPECT_TRUE(f.core.files().open(path) == buffer);
    EXPECT_TRUE(f.runUntil([&] { return buffer->text() == "one\n"; }));
}

TEST_CASE("the project file list follows the directories it watches") {
    file_watch_test::Fixture f;
    auto &project = f.core.project();
    const auto root = f.project;
    file_watch_test::write(root / "a.cpp", "");
    project.refreshNow();
    auto has = [&project](const std::filesystem::path &path) {
        auto &files = project.files();
        return std::find(files.begin(), files.end(), path) != files.end();
    };
    EXPECT_TRUE(has(root / "a.cpp"));

    file_watch_test::write(root / "b.cpp", "");
    EXPECT_TRUE(f.runUntil([&] { return has(root / "b.cpp"); }));

    // A new directory is noticed, and then files in it.
    std::filesystem::create_directory(root / "new");
    file_watch_test::write(root / "new" / "c.cpp", "");
    EXPECT_TRUE(f.runUntil([&] { return has(root / "new" / "c.cpp"); }));
    file_watch_test::write(root / "new" / "d.cpp", "");
    EXPECT_TRUE(f.runUntil([&] { return has(root / "new" / "d.cpp"); }));

    std::filesystem::remove(root / "a.cpp");
    EXPECT_TRUE(f.runUntil([&] { return !has(root / "a.cpp"); }));
}

TEST_CASE("the project settings follow changes to .medit.json") {
    file_watch_test::Fixture f;
    auto &project = f.core.project();
    project.refreshNow();
    ASSERT_EQ(project.settings().runCommand, "");
    file_watch_test::write(f.project / ".medit.json",
                           R"({"run": "./app --flag"})");
    EXPECT_TRUE(f.runUntil(
        [&] { return project.settings().runCommand == "./app --flag"; }));
}

TEST_CASE("the editors follow the tab width and j/k settings") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto *editor = window.currentEditor();
    ASSERT_EQ(editor->bufferView().tabWidth(), 4u);
    EXPECT_TRUE(editor->verticalByColumn());

    file_watch_test::write(
        f.project / ".medit.json",
        R"({"tab_width": 8, "vertical_movement": "character"})");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 8; }));
    EXPECT_FALSE(editor->verticalByColumn());
    EXPECT_EQ(window._console->bufferView().tabWidth(), 8u);

    // A toggle lasts until the setting itself changes, not just any refresh.
    window.toggleVerticalMovement();
    EXPECT_TRUE(editor->verticalByColumn());
    file_watch_test::write(f.project / "other.txt", "");
    f.runFor(std::chrono::milliseconds{400});
    EXPECT_TRUE(editor->verticalByColumn());

    // Removed settings: the defaults again.
    file_watch_test::write(f.project / ".medit.json", "{}");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 4; }));
    EXPECT_TRUE(editor->verticalByColumn());
}

TEST_CASE("the settings window writes .medit.json, which the editors follow") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto type = [&](std::string_view text) {
        for (char c : text) {
            key({Key::Text, c});
        }
    };
    auto json = [&] {
        auto file = std::ifstream{f.project / ".medit.json"};
        return Json::Parse(file);
    };
    auto has = [&](const std::string &name) {
        const auto all = json();
        return all.find(name) != all.end();
    };
    file_watch_test::write(f.project / ".medit.json",
                           R"({"debug2": {"command": "tests"}})");
    f.core.project().refreshNow();
    auto *editor = window.currentEditor();

    StandardCommands::get().namedCommands.at("settings").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    EXPECT_EQ(static_cast<std::string>(window.popup()->title()),
              "Project settings: .medit.json");

    key({Key::Text, 'l'}); // tab_width: from the default, 4.
    EXPECT_EQ(json()["tab_width"].value, "5");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 5; }));

    key({Key::Down});
    key({Key::Right}); // vertical_movement
    EXPECT_EQ(json()["vertical_movement"].string(), "character");
    EXPECT_TRUE(f.runUntil([&] { return !editor->verticalByColumn(); }));
    type("d"); // Back to the default.
    EXPECT_FALSE(has("vertical_movement"));
    EXPECT_TRUE(f.runUntil([&] { return editor->verticalByColumn(); }));

    key({Key::Down}); // keymap
    key({Key::Down}); // auto_close_brace
    key({Key::Down}); // ctrl_keys
    key({Key::Down}); // configure, after the Build heading
    key({Key::Down}); // build
    key({Key::Text, '\n'});
    type("make -j8");
    EXPECT_FALSE(has("build")); // Not yet.
    key({Key::Text, '\n'});
    EXPECT_EQ(json()["build"].string(), "make -j8");
    EXPECT_TRUE(f.runUntil([&] {
        return f.core.project().settings().buildCommand == "make -j8";
    }));
    // The rest of the file is kept, and nothing went to the file behind.
    EXPECT_EQ(json()["debug2"]["command"].string(), "tests");
    EXPECT_EQ(window._editors.front()->buffer().text(), "");

    key({Key::Escape});
    EXPECT_EQ(window.popup(), nullptr);
}

TEST_CASE("an edit of the global settings outside medit is followed") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto *editor = window.currentEditor();
    const auto global = globalSettingsPath();
    std::filesystem::create_directories(global.parent_path());
    // Watched from the next change of the file list on.
    auto &project = f.core.project();
    file_watch_test::write(f.project / "x.txt", "");
    EXPECT_TRUE(f.runUntil([&] {
        return project.watchedDirectories().contains(global.parent_path());
    }));

    file_watch_test::write(global, R"({"tab_width": 7})");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 7; }));

    // The column limit, 80 unless set; the project's own value first.
    EXPECT_EQ(editor->bufferView().columnLimit(), 80u);
    file_watch_test::write(global, R"({"column_limit": 100})");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().columnLimit() == 100; }));
    file_watch_test::write(f.project / ".medit.json", R"({"column_limit": 0})");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().columnLimit() == 0; }));
    EXPECT_EQ(window._console->bufferView().columnLimit(), 80u);
}

TEST_CASE("global settings apply where the project does not set them") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    const auto global = globalSettingsPath();
    ASSERT_EQ(global, f.home.path / ".config/medit/settings.json");
    auto *editor = window.currentEditor();

    StandardCommands::get().namedCommands.at("settings").f(window._env);
    key({Key::Tab}); // The global settings.
    EXPECT_EQ(static_cast<std::string>(window.popup()->title()),
              "Global settings: ~/.config/medit/settings.json");
    auto *form = dynamic_cast<SettingsForm *>(window.popup()->content());
    ASSERT_NE(form, nullptr);
    // Editor and its five global settings (with keymap and
    // auto_close_brace), Paths and build_jobs, Files and the two autosave
    // settings, Display, wheel_lines, signs, column_limit and git_blame,
    // Sharing and its eight.
    EXPECT_EQ(form->rows(), 25u);

    key({Key::Text, 'l'});
    key({Key::Text, 'l'}); // tab_width 6, created with its directory.
    ASSERT_EQ(std::filesystem::exists(global), true);
    EXPECT_EQ(Json::LoadFile(global.string())["tab_width"].value, "6");
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 6; }));

    // The project's own value goes first.
    key({Key::Tab}); // The configuration,
    key({Key::Tab}); // and back to the project.
    EXPECT_EQ(static_cast<std::string>(window.popup()->title()),
              "Project settings: .medit.json");
    key({Key::Text, 'h'}); // From the global 6 to 5.
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 5; }));
    key({Key::Tab});
    auto rows = std::string{};
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t, size_t, FStringView text) {
        rows += static_cast<std::string>(FString{text}) + "\n";
    });
    window.popup()->draw(screen);
    EXPECT_NE(rows.find("global  (project: 5)"), std::string::npos);

    // Without the project's value, the global one again.
    key({Key::Tab});
    key({Key::Tab});
    key({Key::Text, 'd'});
    EXPECT_TRUE(
        f.runUntil([&] { return editor->bufferView().tabWidth() == 6; }));
    key({Key::Escape});
}

TEST_CASE("open_character_test opens a file of wide characters and tabs") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    const auto path =
        std::filesystem::temp_directory_path() / "medit-character-test.txt";
    std::filesystem::remove(path);

    StandardCommands::get()
        .namedCommands.at("open_character_test")
        .f(window._env);
    auto &buffer = window.currentEditor()->buffer();
    EXPECT_TRUE(buffer.file()->path() == path);
    EXPECT_TRUE(buffer.text().find("日本語") != std::string::npos);
    EXPECT_TRUE(buffer.text().find("\t") != std::string::npos);

    // Again, with edits: shown as it is, not written over.
    insert(Cursor{buffer, 0, 0}, FString{"mine "});
    StandardCommands::get()
        .namedCommands.at("open_character_test")
        .f(window._env);
    EXPECT_TRUE(window.currentEditor()->buffer().text().starts_with("mine "));
    f.core.files().close(f.core.files().find(path));
    std::filesystem::remove(path);
}

TEST_CASE("a .gitignore change updates the Git file list") {
    file_watch_test::Fixture f;
    auto &project = f.core.project();
    const auto root = f.project;
    auto runner = createCommandRunner();
    ASSERT_EQ(runner->run({{"git", "init", "-q"}, root}).exitCode, 0);
    file_watch_test::write(root / "kept.txt", "");
    file_watch_test::write(root / "dropped.txt", "");
    project.refreshNow();
    EXPECT_FALSE(project.projectFiles().fellBack);
    auto has = [&project](const std::filesystem::path &path) {
        auto &files = project.files();
        return std::find(files.begin(), files.end(), path) != files.end();
    };
    EXPECT_TRUE(has(root / "dropped.txt"));

    file_watch_test::write(root / ".gitignore", "dropped.txt\n");
    EXPECT_TRUE(f.runUntil([&] { return !has(root / "dropped.txt"); }));
    EXPECT_TRUE(has(root / "kept.txt"));
}

TEST_CASE("the changed files follow edits in directories without changes") {
    file_watch_test::Fixture f;
    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        const auto result = runner->run({arguments, f.project});
        if (result.exitCode) {
            throw std::runtime_error("git failed: " + result.errors);
        }
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    const auto root = f.project;
    file_watch_test::write(root / "top.cpp", "a");
    std::filesystem::create_directories(root / "src" / "views");
    file_watch_test::write(root / "src" / "views" / "view.cpp", "a");
    git({"add", "--all"});
    git({"commit", "-q", "-m", "base"});

    auto &project = f.core.project();
    project.showChanges(true);
    EXPECT_TRUE(f.runUntil([&] { return project.files().empty(); }));
    project.refreshNow();
    ASSERT_EQ(project.files().size(), 0u);
    // Where no file has changes yet. (Waiting for the list alone is not
    // enough to test this: git status can rewrite .git/index right after a
    // commit, which refreshes the list anyway.)
    EXPECT_TRUE(project.watchedDirectories().contains(root / "src" / "views"));

    // No changed file there yet: the directory is watched anyway.
    file_watch_test::write(root / "src" / "views" / "view.cpp", "b");
    EXPECT_TRUE(f.runUntil([&] {
        return project.files() == std::vector<std::filesystem::path>{
                                      root / "src" / "views" / "view.cpp"};
    }));
    EXPECT_EQ(
        project.projectFiles().status.at(root / "src" / "views" / "view.cpp"),
        " M");

    // And the file drops out when its change is undone.
    file_watch_test::write(root / "src" / "views" / "view.cpp", "a");
    EXPECT_TRUE(f.runUntil([&] { return project.files().empty(); }));
}

TEST_CASE("an open diff view follows its file") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();

    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        const auto result = runner->run({arguments, f.project});
        if (result.exitCode) {
            throw std::runtime_error("git failed: " + result.errors);
        }
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    const auto path = f.project / "sub" / "a.txt";
    file_watch_test::write(path, "one\ntwo\nthree\n");
    git({"add", "--all"});
    git({"commit", "-q", "-m", "base"});
    file_watch_test::write(path, "one\nTWO\nthree\n");
    auto &project = f.core.project();
    project.showChanges(true);
    project.refreshNow();

    showGitDiff(window._env, path);
    auto *editor = window.currentEditor();
    // Made on the job thread.
    EXPECT_TRUE(f.runUntil([&] {
        return editor->buffer().text().find("+TWO") != std::string::npos;
    }));
    auto &shown = editor->buffer();
    ASSERT_NE(shown.text().find("+TWO"), std::string::npos);
    const auto lines = shown.lines().size();
    editor->cursor({shown, 1, lines - 2});

    // Changed again on disk: the diff follows, the cursor keeps its line.
    file_watch_test::write(path, "one\nTWO\nthree\nfour\n");
    EXPECT_TRUE(f.runUntil(
        [&] { return shown.text().find("+four") != std::string::npos; }));
    EXPECT_EQ(&editor->buffer(), &shown);
    EXPECT_EQ(editor->cursor().y(), lines - 2);
    EXPECT_FALSE(shown.isChanged());

    // Staged: still the same diff from HEAD, made again for the index.
    git({"add", "sub/a.txt"});
    f.runFor(std::chrono::milliseconds{300});
    EXPECT_NE(shown.text().find("+four"), std::string::npos);

    // Back as committed: no changes.
    git({"reset", "-q"});
    file_watch_test::write(path, "one\ntwo\nthree\n");
    EXPECT_TRUE(f.runUntil([&] {
        return shown.text().find("No changes in sub/a.txt") !=
               std::string::npos;
    }));
}

TEST_CASE("with the changed source, opening a project file shows its diff") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();

    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        const auto result = runner->run({arguments, f.project});
        if (result.exitCode) {
            throw std::runtime_error("git failed: " + result.errors);
        }
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    file_watch_test::write(f.project / "gone.txt", "old line\n");
    file_watch_test::write(f.project / "kept.txt", "kept\n");
    git({"add", "--all"});
    git({"commit", "-q", "-m", "base"});
    std::filesystem::remove(f.project / "gone.txt");

    auto &project = f.core.project();
    project.showChanges(true);
    project.refreshNow();
    // Only files with changes; the committed, unchanged settings file is
    // not listed.
    EXPECT_TRUE((project.files() ==
                 std::vector<std::filesystem::path>{f.project / "gone.txt"}));
    // The locator still has every file, and opens the file itself.
    const auto &all = project.allFiles();
    EXPECT_TRUE(std::find(all.begin(), all.end(), f.project / "kept.txt") !=
                all.end());

    // The tree names the source, also when it is opened after the switch.
    window.focusSidebar();
    ASSERT_EQ(window._sidebar.title(), " Changes");

    window.openProjectFile(f.project / "gone.txt");
    // Git runs on the job thread.
    EXPECT_TRUE(f.runUntil([&] {
        return window.currentEditor()->buffer().text().find("-old line") !=
               std::string::npos;
    }));
    auto &shown = window.currentEditor()->buffer();
    EXPECT_TRUE(shown.text().find("-old line") != std::string::npos);
    // The diff view cannot be saved, and saving says so.
    EXPECT_FALSE(shown.save());
    EXPECT_TRUE(shown.file()->isReadOnly());
    StandardCommands::get().namedCommands.at("save").f(window._env);
    EXPECT_TRUE(std::string{window._statusMessage}.find("read-only") !=
                std::string::npos);

    // Opening it again shows the same buffer, not another copy.
    window.openProjectFile(f.project / "gone.txt");
    f.runFor(std::chrono::milliseconds{300});
    EXPECT_TRUE(&window.currentEditor()->buffer() == &shown);

    // F2 goes from the diff to the file itself: here it is deleted.
    window.gotoDefinition();
    EXPECT_TRUE(&window.currentEditor()->buffer() == &shown);

    // A file without changes (not listed, but e.g. opened from elsewhere)
    // opens as a file.
    window.openProjectFile(f.project / "kept.txt");
    ASSERT_EQ(window.currentEditor()->buffer().text(), "kept\n");

    // When its change is gone, a file drops out of the list.
    file_watch_test::write(f.project / "gone.txt", "old line\n");
    EXPECT_TRUE(f.runUntil([&] { return project.files().empty(); }));

    // With the other sources the file itself opens.
    project.showChanges(false);
    window.openProjectFile(f.project / "kept.txt");
    ASSERT_EQ(window.currentEditor()->buffer().text(), "kept\n");

    // F2 in the diff of a changed file opens it on the line under the
    // cursor.
    file_watch_test::write(f.project / "kept.txt", "kept\nadded\n");
    // Its buffer is open already, and follows the file first.
    EXPECT_TRUE(f.runUntil([&] {
        auto buffer = f.core.files().find(f.project / "kept.txt");
        return buffer && buffer->text() == "kept\nadded\n";
    }));
    project.showChanges(true);
    project.refreshNow();
    window.openProjectFile(f.project / "kept.txt");
    EXPECT_TRUE(f.runUntil([&] {
        return window.currentEditor()->buffer().text().find("+added") !=
               std::string::npos;
    }));
    {
        auto *editor = window.currentEditor();
        const auto text = editor->buffer().text();
        ASSERT_NE(text.find("+added"), std::string::npos);
        const auto added =
            std::count(text.begin(), text.begin() + text.find("+added"), '\n');
        editor->cursor({2, static_cast<size_t>(added)}); // On "added"
        window.gotoDefinition();
        EXPECT_EQ(window.currentEditor()->buffer().text(), "kept\nadded\n");
        EXPECT_EQ(window.currentEditor()->cursor().y(), 1u);
        EXPECT_EQ(window.currentEditor()->cursor().x(), 1u);
    }
}

TEST_CASE("the git log view shows a commit on enter") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    f.core.plugins().createPlugin<GitLogNavigation>();

    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        const auto result = runner->run({arguments, f.project});
        if (result.exitCode) {
            throw std::runtime_error("git failed: " + result.errors);
        }
        return result.output;
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    file_watch_test::write(f.project / "a.txt", "first\n");
    git({"add", "--all"});
    git({"commit", "-q", "-m", "First commit"});
    file_watch_test::write(f.project / "a.txt", "second\n");
    git({"commit", "-q", "-am", "Second commit"});
    const auto first = git({"rev-parse", "--short", "HEAD~"});

    showGitLog(window._env, false);
    auto *editor = window.currentEditor();
    auto &log = editor->buffer();
    ASSERT_EQ(log.lines().size(), 2u);
    EXPECT_TRUE(log.text().find("Second commit") < log.text().find("First"));
    EXPECT_TRUE(log.file()->isReadOnly());

    auto &enter = StandardCommands::get().namedCommands.at("follow_or_down");
    editor->cursor({log, 0, 1});
    enter.f(window._env);
    auto &shown = editor->buffer();
    EXPECT_TRUE(&shown != &log);
    EXPECT_TRUE(shown.text().starts_with("commit "));
    EXPECT_TRUE(shown.text().find("First commit") != std::string::npos);
    EXPECT_TRUE(shown.text().find("+first") != std::string::npos);
    EXPECT_TRUE(shown.text().find(first.substr(0, 7)) != std::string::npos);

    // The log again reuses its buffer.
    showGitLog(window._env, false);
    EXPECT_TRUE(&editor->buffer() == &log);

    // Enter in an ordinary buffer still moves down.
    window.open(f.project / "a.txt");
    enter.f(window._env);
    ASSERT_EQ(editor->cursor().y(), 1u);
}

TEST_CASE("build and run work in the project root without changing ours") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(
        f.project / ".medit.json",
        R"({"build": "pwd > built.txt", "run": "pwd > ran.txt"})");
    f.core.project().refreshNow(); // Reads the settings again.
    const auto before = std::filesystem::current_path();

    ::build(window._env, {});
    ::run(window._env, false); // The test suite has its own run().
    auto read = [](const std::filesystem::path &path) {
        auto file = std::ifstream{path};
        auto line = std::string{};
        std::getline(file, line);
        return line;
    };
    EXPECT_TRUE(f.runUntil([&] {
        return !read(f.project / "built.txt").empty() &&
               !read(f.project / "ran.txt").empty();
    }));
    ASSERT_EQ(std::filesystem::path{read(f.project / "built.txt")}, f.project);
    ASSERT_EQ(std::filesystem::path{read(f.project / "ran.txt")}, f.project);
    ASSERT_EQ(std::filesystem::current_path(), before);
    window._env->consoleCommands().stopAll();
}

TEST_CASE("a build configures a new build directory first, with variables") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    // A configure that makes the cache, as CMake would.
    file_watch_test::write(f.project / ".medit.json", R"({
        "configure": "mkdir -p \"${BUILD_DIR}\" && touch \"${BUILD_DIR}/CMakeCache.txt\" && echo configure >> steps.txt",
        "build": "echo build ${BUILD_TYPE} >> steps.txt",
        "run": "pwd > ran.txt",
        "working_dir": "${BUILD_DIR}/bin"
    })");
    f.core.project().refreshNow();
    auto read = [](const std::filesystem::path &path) {
        auto file = std::ifstream{path};
        auto ss = std::ostringstream{};
        ss << file.rdbuf();
        return ss.str();
    };
    auto done = false;
    ::build(window._env, [&](bool succeeded) { done = succeeded; });
    EXPECT_TRUE(f.runUntil([&] { return done; }));
    EXPECT_EQ(read(f.project / "steps.txt"), "configure\nbuild Debug\n");

    // Configured now: only the build.
    done = false;
    ::build(window._env, [&](bool succeeded) { done = succeeded; });
    EXPECT_TRUE(f.runUntil([&] { return done; }));
    EXPECT_EQ(read(f.project / "steps.txt"),
              "configure\nbuild Debug\nbuild Debug\n");

    // working_dir is set, so run starts there, and it is created.
    ::run(window._env, false);
    const auto bin = f.project / "build" / "default" / "bin";
    EXPECT_TRUE(f.runUntil([&] { return !read(bin / "ran.txt").empty(); }));
    EXPECT_EQ(read(bin / "ran.txt"), bin.string() + "\n");
    window._env->consoleCommands().stopAll();
}

TEST_CASE("a CMake project gets the CMake commands") {
    file_watch_test::Fixture f;
    file_watch_test::write(f.project / "CMakeLists.txt", "");
    file_watch_test::write(f.project / ".medit.json", R"({"test": "mine"})");
    f.core.project().refreshNow();
    const auto &settings = f.core.project().settings();
    EXPECT_EQ(settings.configureCommand,
              std::string{ProjectSettings::cmakeConfigure});
    EXPECT_EQ(settings.buildCommand, std::string{ProjectSettings::cmakeBuild});
    EXPECT_EQ(settings.testCommand, "mine");
}

TEST_CASE("back and forward reach views without files, and skip deleted "
          "files") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / "a.txt", "a\n");
    file_watch_test::write(f.project / "b.txt", "b\n");
    file_watch_test::write(f.project / "gone.txt", "gone\n");
    auto &commands = StandardCommands::get().namedCommands;
    auto text = [&] { return window.currentEditor()->buffer().text(); };

    window.open(f.project / "a.txt");
    showReadOnly(window._env, "a view", FString{"view\n"});
    window.open(f.project / "gone.txt");
    window.open(f.project / "b.txt");
    // gone.txt is deleted, and its buffer closed.
    std::filesystem::remove(f.project / "gone.txt");
    f.core.files().close(f.core.files().find(f.project / "gone.txt"));

    commands.at("back").f(window._env); // Over gone.txt
    EXPECT_EQ(text(), "view\n");
    commands.at("back").f(window._env);
    EXPECT_EQ(text(), "a\n");
    commands.at("forward").f(window._env);
    EXPECT_EQ(text(), "view\n");
    commands.at("forward").f(window._env); // Over gone.txt
    EXPECT_EQ(text(), "b\n");
}

TEST_CASE("select_configuration switches configuration, for this user") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / ".medit.json", R"({
        "build_type": "Debug",
        "configurations": {"default": {}, "release": {"build_type": "Release"}}
    })");
    auto &project = f.core.project();
    project.refreshNow();
    EXPECT_EQ(project.settings().buildType, "Debug");
    EXPECT_EQ(window.buildStatus(), "default");

    StandardCommands::get()
        .namedCommands.at("select_configuration")
        .f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    window._env->key({Key::Down});
    window.keyPress(window._env);
    window._env->key({Key::Text, '\n'});
    window.keyPress(window._env);
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_TRUE(
        f.runUntil([&] { return project.settings().buildType == "Release"; }));
    EXPECT_EQ(window.buildStatus(), "release");
    // Not in the shared .medit.json.
    auto file = std::ifstream{f.project / ".medit.json"};
    auto content = std::string{std::istreambuf_iterator<char>{file}, {}};
    EXPECT_EQ(content.find("\"configuration\""), std::string::npos);
}

TEST_CASE("the configuration tab writes the current configuration") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / ".medit.json", R"({
        "build": "make",
        "run": "./app ${BUILD_DIR}",
        "configurations": {"default": {}, "release": {}}
    })");
    auto &project = f.core.project();
    project.refreshNow();
    ASSERT_EQ(project.selectConfiguration("release"), "");
    project.refreshNow();
    ASSERT_EQ(project.settings().configuration, "release");

    StandardCommands::get().namedCommands.at("settings").f(window._env);
    key({Key::Tab});
    key({Key::Tab});
    EXPECT_EQ(static_cast<std::string>(window.popup()->title()),
              "Configuration: release in .medit.json");
    auto rows = std::string{};
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t, size_t, FStringView text) {
        rows += static_cast<std::string>(FString{text}) + "\n";
    });
    window.popup()->draw(screen);
    EXPECT_NE(rows.find("project"), std::string::npos); // Inherited

    // The run row: what it expands to, in full, below the form.
    key({Key::Down}); // build
    key({Key::Down}); // test
    key({Key::Down}); // run
    rows.clear();
    window.popup()->draw(screen);
    EXPECT_NE(
        rows.find("→ ./app " + (f.project / "build" / "release").string()),
        std::string::npos);
    key({Key::Up});
    key({Key::Up});
    key({Key::Up}); // Back to configure

    key({Key::Down}); // configure -> build
    key({Key::Text, '\n'});
    // The field starts from the project's value.
    for (char c : std::string_view{" -j8"}) {
        key({Key::Text, c});
    }
    key({Key::Text, '\n'});
    auto json = Json::LoadFile((f.project / ".medit.json").string());
    EXPECT_EQ(json["configurations"]["release"]["build"].string(), "make -j8");
    EXPECT_EQ(json["build"].string(), "make");
    EXPECT_TRUE(f.runUntil(
        [&] { return project.settings().buildCommand == "make -j8"; }));
    key({Key::Escape});
}

TEST_CASE("a run target is chosen in a list, and run in its directory") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    // A configured build directory with the File API reply CMake writes.
    const auto build = f.project / "build" / "default";
    const auto reply = build / ".cmake/api/v1/reply";
    std::filesystem::create_directories(reply);
    file_watch_test::write(build / "CMakeCache.txt", "");
    file_watch_test::write(
        reply / "index-1.json",
        R"({"objects": [{"kind": "codemodel", "jsonFile": "cm.json"}]})");
    file_watch_test::write(reply / "cm.json",
                           R"({"configurations": [{"name": "Debug",
        "targets": [{"name": "app", "jsonFile": "app.json"}]}]})");
    file_watch_test::write(reply / "app.json",
                           R"({"name": "app", "type": "EXECUTABLE",
        "artifacts": [{"path": "app"}]})");
    file_watch_test::write(build / "app", "#!/bin/sh\npwd > ran.txt\n");
    std::filesystem::permissions(build / "app",
                                 std::filesystem::perms::owner_all);

    auto &project = f.core.project();
    project.refreshRunTargets();
    EXPECT_TRUE(f.runUntil([&] { return project.runTargets().find("app"); }));
    EXPECT_EQ(project.currentTarget(), nullptr);

    StandardCommands::get().namedCommands.at("select_target").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    key({Key::Text, '\n'});
    EXPECT_EQ(window.popup(), nullptr);
    ASSERT_NE(project.currentTarget(), nullptr);
    EXPECT_EQ(project.currentTarget()->id, "app");
    EXPECT_EQ(window.buildStatus(), "app");
    // For this user, also after a restart.
    EXPECT_EQ(ProjectSettings::storedState(project.settings().root, "target"),
              "app");

    // Ctrl+F5: build (nothing to build here), then run it in ${WORKING_DIR}.
    key({Key::F5, {}, Modifiers::Ctrl});
    auto read = [](const std::filesystem::path &path) {
        auto file = std::ifstream{path};
        auto line = std::string{};
        std::getline(file, line);
        return line;
    };
    EXPECT_TRUE(f.runUntil([&] { return !read(build / "ran.txt").empty(); }));
    EXPECT_EQ(std::filesystem::path{read(build / "ran.txt")}, build);
    window._env->consoleCommands().stopAll();
}

TEST_CASE("the empty start buffer is not saved, and goes when a file opens") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / "a.txt", "a\n");
    file_watch_test::write(f.project / "b.txt", "b\n");
    auto &files = f.core.files();
    auto start = window.currentEditor()->buffer().shared_from_this();
    ASSERT_EQ(start->isUntouchedScratch(), true);
    const auto isOpen = [&](const std::shared_ptr<Buffer> &buffer) {
        return std::find(files.buffers().begin(),
                         files.buffers().end(),
                         buffer) != files.buffers().end();
    };
    ASSERT_EQ(isOpen(start), true);

    // Ctrl+S (as before Ctrl+B builds) asks nothing for it.
    StandardCommands::get().namedCommands.at("save").f(window._env);
    EXPECT_TRUE(window.currentEditor()->buffer().isUntouchedScratch());
    EXPECT_FALSE(window.interactions().isOperationBuffer(
        &window.currentEditor()->buffer()));

    window.open(f.project / "a.txt");
    EXPECT_FALSE(isOpen(start));
    start.reset();
    // As main() does after opening the file given at the start: the buffer
    // is gone already.
    window.currentEditor()->removeEmptyUnsavedBufferHistory();

    // A new buffer with text in it is kept.
    StandardCommands::get().namedCommands.at("new_file").f(window._env);
    auto written = window.currentEditor()->buffer().shared_from_this();
    window._env->key({Key::Text, 'i'});
    window.keyPress(window._env);
    window._env->key({Key::Text, 'x'});
    window.keyPress(window._env);
    EXPECT_FALSE(written->isUntouchedScratch());
    window.open(f.project / "b.txt");
    EXPECT_TRUE(isOpen(written));
}

TEST_CASE("restart_medit asks first when something is unsaved") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "a\n");
    window.open(f.project / "a.txt");
    key({Key::Text, 'i'});
    key({Key::Text, 'x'}); // Unsaved
    key({Key::Escape});

    medit::main::startArguments = {"--cli", "a.txt"};
    StandardCommands::get().namedCommands.at("restart_medit").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    key({Key::Text, 'n'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_FALSE(medit::main::shouldRestart);

    StandardCommands::get().namedCommands.at("restart_medit").f(window._env);
    key({Key::Text, 'y'});
    EXPECT_TRUE(medit::main::shouldRestart);
    EXPECT_EQ(medit::main::restartArguments.size(), 2u);
    EXPECT_EQ(medit::main::restartArguments.at(1), "a.txt");
    // Not to restart the tests.
    medit::main::shouldRestart = false;
    medit::main::shouldQuit = false;
    f.gui.start();
}

TEST_CASE("autosave saves after the last edit, and a failed save stays shown") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto read = [](const std::filesystem::path &path) {
        auto file = std::ifstream{path};
        auto ss = std::ostringstream{};
        ss << file.rdbuf();
        return ss.str();
    };
    // On by default.
    file_watch_test::write(f.project / ".medit.json", "{}");
    window._autosaveDelay = std::chrono::milliseconds{50};
    f.core.project().refreshNow();
    file_watch_test::write(f.project / "a.txt", "a\n");
    window.open(f.project / "a.txt");

    key({Key::Text, 'i'});
    key({Key::Text, 'x'});
    EXPECT_EQ(read(f.project / "a.txt"), "a\n"); // Not yet.
    EXPECT_TRUE(
        f.runUntil([&] { return read(f.project / "a.txt") == "xa\n"; }));
    EXPECT_FALSE(window.currentEditor()->buffer().isChanged());
    EXPECT_EQ(window.saveProblems(), "");

    // A file that cannot be written: shown until it is saved.
    std::filesystem::permissions(f.project / "a.txt",
                                 std::filesystem::perms::owner_read);
    key({Key::Text, 'y'});
    EXPECT_TRUE(f.runUntil([&] { return !window.saveProblems().empty(); }));
    EXPECT_EQ(window.saveProblems(), "not saved: a.txt (could not write)");
    EXPECT_TRUE(window.currentEditor()->buffer().isChanged());

    std::filesystem::permissions(f.project / "a.txt",
                                 std::filesystem::perms::owner_all);
    key({Key::Text, 'z'});
    EXPECT_TRUE(f.runUntil([&] { return window.saveProblems().empty(); }));
    EXPECT_EQ(read(f.project / "a.txt"), "xyza\n");
}

TEST_CASE("with autosave off nothing is saved by itself") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / ".medit.json", R"({"autosave": "off"})");
    f.core.project().refreshNow();
    window._autosaveDelay = std::chrono::milliseconds{50};
    file_watch_test::write(f.project / "a.txt", "a\n");
    window.open(f.project / "a.txt");
    window._env->key({Key::Text, 'i'});
    window.keyPress(window._env);
    window._env->key({Key::Text, 'x'});
    window.keyPress(window._env);
    f.runFor(std::chrono::milliseconds{300});
    EXPECT_TRUE(window.currentEditor()->buffer().isChanged());
}

TEST_CASE("an editor has a title row with its file's name, if it has one") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    window.resize(80, 20);
    auto *editor = window.currentEditor();
    // Unnamed: no title row, the text starts at the top.
    EXPECT_EQ(editor->headerText(), "");
    EXPECT_EQ(editor->bufferView().y(), editor->y());

    std::filesystem::create_directories(f.project / "src");
    file_watch_test::write(f.project / "src" / "a.txt", "a\n");
    window.open(f.project / "src" / "a.txt");
    editor = window.currentEditor();
    EXPECT_EQ(editor->headerText(), "src/a.txt");
    EXPECT_EQ(editor->bufferView().y(), editor->y() + 1);
    EXPECT_EQ(editor->bufferView().height(), editor->height() - 1);
    window._env->key({Key::Text, 'i'});
    window.keyPress(window._env);
    window._env->key({Key::Text, 'x'});
    window.keyPress(window._env);
    EXPECT_EQ(editor->headerText(), "src/a.txt *");
}

TEST_CASE("Ctrl+Tab goes through the recent buffers, taken after a moment") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto shown = [&] { return window.currentEditor()->buffer().text(); };
    for (auto name : {"a", "b", "c"}) {
        file_watch_test::write(f.project / (std::string{name} + ".txt"),
                               std::string{name} + "\n");
        window.open(f.project / (std::string{name} + ".txt"));
    }
    ASSERT_EQ(shown(), "c\n");
    window._switchDelay = std::chrono::milliseconds{100};
    const auto ctrlTab = KeyEvent{Key::KeyCombination, '\t', Modifiers::Ctrl};

    // Once, and Enter: the buffer before.
    key(ctrlTab);
    ASSERT_NE(window.popup(), nullptr);
    EXPECT_EQ(shown(), "c\n"); // Not yet.
    key({Key::Text, '\n'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_EQ(shown(), "b\n");

    // Twice: c (the one just left), then a; taken by itself after a moment.
    key(ctrlTab);
    key(ctrlTab);
    EXPECT_EQ(shown(), "b\n");
    EXPECT_TRUE(f.runUntil([&] { return shown() == "a\n"; }));
    EXPECT_EQ(window.popup(), nullptr);

    // Ctrl+PageUp goes the other way, around the end: the least recent.
    key({Key::PageUp, {}, Modifiers::Ctrl});
    key({Key::Text, '\n'});
    EXPECT_EQ(shown(), "c\n");

    // Escape: nothing changes.
    key(ctrlTab);
    key({Key::Escape});
    EXPECT_EQ(window.popup(), nullptr);
    f.runFor(std::chrono::milliseconds{300});
    EXPECT_EQ(shown(), "c\n");
}

TEST_CASE("F8 and show_annotations go through the errors and warnings") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "0\n1\n2\n3\n4\n5\n");
    window.open(f.project / "a.txt");
    auto &buffer = window.currentEditor()->buffer();
    auto annotate = [&](DiagnosticType type, size_t line, std::string text) {
        buffer.diagnostics().push({
            .type = type,
            .source = "test",
            .message = std::move(text),
            .range = {{0, line}, {0, line}},
        });
    };
    annotate(DiagnosticType::Error, 4, "bad");
    annotate(DiagnosticType::Warning, 2, "careful");
    annotate(DiagnosticType::Breakpoint, 3, ""); // Not one to go to.
    auto line = [&] { return window.currentEditor()->cursor().y(); };

    key({Key::F8});
    EXPECT_EQ(line(), 2u);
    key({Key::F8});
    EXPECT_EQ(line(), 4u);
    key({Key::F8}); // Around the end.
    EXPECT_EQ(line(), 2u);
    key({Key::F8, {}, Modifiers::Shift});
    EXPECT_EQ(line(), 4u);

    // The cursor's line: its message in the status line.
    auto status = std::string{};
    screen.mock_cursorStyle_1.nice();
    screen.mock_cursor_2.nice();
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t, size_t y, FStringView text) {
        if (y == window.height() - 1) {
            status += static_cast<std::string>(FString{text});
        }
    });
    window.resize(80, 20);
    window._statusMessage = {};
    window.draw(screen);
    EXPECT_NE(status.find("bad"), std::string::npos);

    StandardCommands::get().namedCommands.at("show_annotations").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    key({Key::Down}); // careful, then bad: the second
    key({Key::Text, '\n'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_EQ(line(), 4u);
}

TEST_CASE("Ctrl+F finds as you type, Enter and Up step, F8 goes on after") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    window.resize(80, 20);
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto type = [&](std::string_view text) {
        for (char c : text) {
            key({Key::Text, c});
        }
    };
    file_watch_test::write(f.project / "a.txt", "Draw\nx draw y\nredraw\n");
    window.open(f.project / "a.txt");
    auto *editor = window.currentEditor();
    auto &buffer = editor->buffer();
    auto at = [&] { return editor->cursor().pos(); };
    auto shownMatches = [&] {
        auto count = size_t{0};
        for (auto &d : buffer.diagnostics().list()) {
            count += d.source.starts_with("search");
        }
        return count;
    };
    editor->cursor({buffer, 0, 1}); // Line 2: the search starts here.

    key({Key::KeyCombination, 'F', Modifiers::Ctrl});
    ASSERT_NE(window.popup(), nullptr);
    type("draw");
    EXPECT_EQ(at(), Position(2, 1)); // The first from the cursor
    EXPECT_EQ(shownMatches(), 3u);   // Every match is shown
    key({Key::Text, '\n'});
    EXPECT_EQ(at(), Position(2, 2)); // redraw
    key({Key::Text, '\n'});
    EXPECT_EQ(at(), Position(0, 0)); // Around the end
    key({Key::Up});
    EXPECT_EQ(at(), Position(2, 2));

    // Alt+C: match case; "Draw" is not found any more.
    key({Key::KeyCombination, 'C', Modifiers::Alt});
    EXPECT_EQ(shownMatches(), 2u);
    // Alt+W: whole words; "redraw" is not one.
    key({Key::KeyCombination, 'W', Modifiers::Alt});
    EXPECT_EQ(shownMatches(), 1u);
    EXPECT_EQ(at(), Position(2, 1));

    // Escape: closed, the matches gone, the cursor stays.
    key({Key::Escape});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_EQ(shownMatches(), 0u);
    EXPECT_EQ(at(), Position(2, 1));

    // F8 goes on with the same query and options: the only one again.
    editor->cursor({buffer, 0, 0});
    key({Key::F8});
    EXPECT_EQ(at(), Position(2, 1));

    // An invalid regex says so in the bar.
    key({Key::KeyCombination, 'F', Modifiers::Ctrl});
    key({Key::KeyCombination, 'R', Modifiers::Alt});
    key({Key::Right}); // After the selected query
    type("(");
    auto *bar = dynamic_cast<FindBar *>(window.popup()->content());
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->query(), "draw(");
    key({Key::Escape});
}

TEST_CASE("find in project starts with the word the cursor is on, selected") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "call draw_line(x);\n");
    window.open(f.project / "a.txt");
    auto *editor = window.currentEditor();
    editor->cursor(Cursor{editor->buffer(), 7, 0}); // On "aw" of draw_line
    auto bar = [&] {
        return dynamic_cast<FindBar *>(window.popup()->content());
    };

    key({Key::KeyCombination, 'F', Modifiers::Alt});
    ASSERT_NE(window.popup(), nullptr);
    ASSERT_NE(bar(), nullptr);
    EXPECT_EQ(bar()->query(), "draw_line");
    key({Key::Text, 'y'}); // Selected: replaced by what is typed
    EXPECT_EQ(bar()->query(), "y");
    key({Key::Escape});

    key({Key::KeyCombination, 'F', Modifiers::Alt});
    key({Key::Backspace}); // Removes it all
    EXPECT_EQ(bar()->query(), "");
    key({Key::Escape});

    // Not on a word: the last search.
    editor->cursor(Cursor{editor->buffer(), 4, 0}); // The space
    key({Key::KeyCombination, 'F', Modifiers::Alt});
    EXPECT_EQ(bar()->query(), window._lastQuery);
    key({Key::Escape});
}

TEST_CASE("Ctrl+O opens a file at the line and column after a colon") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "one\ntwo\nthree\nfour\n");
    file_watch_test::write(f.project / "b.txt", "b\n");
    f.core.project().refreshNow();

    key({Key::KeyCombination, 'O', Modifiers::Ctrl});
    for (char c : std::string_view{"a.txt:3:2"}) {
        key({Key::Text, c});
    }
    // The list is filtered by the name only.
    EXPECT_EQ(window._locator->shownValues().size(), 1u);
    key({Key::Text, '\n'});
    EXPECT_EQ(window.currentEditor()->path(), f.project / "a.txt");
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(1, 2));

    // A line alone: its start.
    key({Key::KeyCombination, 'O', Modifiers::Ctrl});
    for (char c : std::string_view{"a.txt:4"}) {
        key({Key::Text, c});
    }
    key({Key::Text, '\n'});
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(0, 3));
}

TEST_CASE("a file location clicked in the console opens the file there") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / "a.txt", "one\ntwo\nthree\n");
    auto &console = *window._console;
    console.buffer().text(std::string{
        "building...\na.txt:3:2: error: something\nmissing.cpp:1: x\n"});

    console.cursor(Cursor{console.buffer(), 5, 1}); // On "a.txt:3:2"
    EXPECT_TRUE(window.openConsoleLocation());
    EXPECT_EQ(window.currentEditor()->path(), f.project / "a.txt");
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(1, 2));

    console.cursor(Cursor{console.buffer(), 2, 2}); // A file that is not there
    EXPECT_FALSE(window.openConsoleLocation());
    console.cursor(Cursor{console.buffer(), 0, 0}); // No location
    EXPECT_FALSE(window.openConsoleLocation());
}

TEST_CASE("the button in the title row shows and hides the tree") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    screen.mock_draw_3.nice();
    screen.mock_cursorStyle_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / "a.txt", "one\n");
    f.core.project().refreshNow();
    window.open(f.project / "a.txt");
    auto firstRow = std::string{};
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        auto *editor = window._editors.front().get();
        if (y == editor->y() && x == editor->x()) {
            firstRow = static_cast<std::string>(FString{text});
        }
    });
    window.resize(100, 30);
    window.draw(screen);
    EXPECT_EQ(firstRow.rfind("▸ a.txt", 0), 0u);
    EXPECT_FALSE(window._sidebar.visible());

    auto *editor = window._editors.front().get();
    window.mouseDown(static_cast<int>(editor->x()),
                     static_cast<int>(editor->y()));
    EXPECT_TRUE(window._sidebar.visible());
    window.draw(screen);
    editor = window._editors.front().get();
    EXPECT_EQ(firstRow.rfind("◂", 0), 0u);
    window.mouseDown(static_cast<int>(editor->x()),
                     static_cast<int>(editor->y()));
    EXPECT_FALSE(window._sidebar.visible());
}

TEST_CASE("a popup's text field does not change the window's title") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    auto title = std::string{};
    screen.mock_title_1.onCall([&](std::string text) { title = text; });
    screen.mock_draw_3.nice();
    screen.mock_cursorStyle_1.nice();
    screen.mock_cursor_2.nice();
    screen.mock_clear_0.nice();
    screen.mock_refresh_0.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "one\n");
    window.open(f.project / "a.txt");
    window.resize(100, 30);
    window.refreshScreen();
    EXPECT_EQ(title, "a.txt - medit");

    key({Key::KeyCombination, 'P', Modifiers::Ctrl}); // The palette
    key({Key::Text, 'x'});
    window.triggerRedraw();
    window.refreshScreen();
    EXPECT_EQ(title, "a.txt - medit");
    // Its list shows no column limit.
    EXPECT_EQ(window._commandPalette->bufferView().columnLimitShown(), 0u);
    EXPECT_EQ(window.currentEditor()->bufferView().columnLimitShown(), 0u);
    key({Key::Escape});
    EXPECT_EQ(window.currentEditor()->bufferView().columnLimitShown(), 80u);
}

TEST_CASE("a click on a row of Ctrl+O's list or the palette chooses it") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    screen.mock_draw_3.nice();
    screen.mock_cursorStyle_1.nice();
    screen.mock_cursor_2.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "a\n");
    file_watch_test::write(f.project / "b.txt", "b\n");
    f.core.project().refreshNow();
    window.resize(100, 30);

    key({Key::KeyCombination, 'O', Modifiers::Ctrl});
    window.draw(screen); // Places the list
    auto &list = window._locator->list();
    const auto values = window._locator->shownValues();
    const auto b = std::find(values.begin(), values.end(), "b.txt");
    ASSERT_EQ(static_cast<bool>(b != values.end()), true);
    const auto row = static_cast<int>(b - values.begin());
    window.mouseDown(static_cast<int>(list.x()) + 1,
                     static_cast<int>(list.y()) + row);
    EXPECT_EQ(window.currentEditor()->path(), f.project / "b.txt");
    EXPECT_TRUE(window.popup() == nullptr || window.popup()->isClosed());
    window.draw(screen); // As after every event: the closed popup goes.

    key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    for (char c : std::string_view{"help"}) {
        key({Key::Text, c});
    }
    window.draw(screen);
    auto &commands = window._commandPalette->list();
    window.mouseDown(static_cast<int>(commands.x()) + 1,
                     static_cast<int>(commands.y()));
    EXPECT_NE(window.currentEditor()->buffer().text().find("# medit help"),
              std::string::npos);
}

TEST_CASE("project_files: Git's files, or all; the tree's changes only") {
    file_watch_test::Fixture f;
    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        if (runner->run({arguments, f.project}).exitCode) {
            throw std::runtime_error("git failed");
        }
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    file_watch_test::write(f.project / ".gitignore", "ignored.cpp\n");
    file_watch_test::write(f.project / "a.cpp", "a\n");
    file_watch_test::write(f.project / "ignored.cpp", "i\n");
    git({"add", "a.cpp", ".gitignore"});
    git({"commit", "-q", "-m", "base"});
    file_watch_test::write(f.project / "new.cpp", "n\n"); // Not committed
    auto &project = f.core.project();
    auto has = [&](const std::vector<std::filesystem::path> &files,
                   const char *name) {
        return std::find(files.begin(), files.end(), f.project / name) !=
               files.end();
    };

    project.refreshNow();
    EXPECT_TRUE(has(project.files(), "a.cpp"));
    EXPECT_TRUE(has(project.files(), "new.cpp"));
    EXPECT_FALSE(has(project.files(), "ignored.cpp"));

    file_watch_test::write(f.project / ".medit.json",
                           R"({"project_files": "all"})");
    project.refreshNow();
    EXPECT_TRUE(has(project.files(), "ignored.cpp"));

    // The tree's changes: only new.cpp there, Ctrl+O still sees them all.
    project.showChanges(true);
    EXPECT_TRUE(f.runUntil([&] { return !has(project.files(), "a.cpp"); }));
    EXPECT_TRUE(has(project.files(), "new.cpp"));
    EXPECT_TRUE(has(project.allFiles(), "a.cpp"));
    EXPECT_TRUE(has(project.allFiles(), "ignored.cpp"));
    project.showChanges(false);
    EXPECT_TRUE(f.runUntil([&] { return has(project.files(), "a.cpp"); }));

    // The ± in the tree's heading does the same.
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    screen.mock_draw_3.nice();
    screen.mock_cursorStyle_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    window.resize(100, 30);
    window.toggleSidebar();
    window.updateSidebarFiles();
    auto heading = std::string{};
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        if (y == 0 && x == 0) {
            heading = static_cast<std::string>(FString{text});
        }
    });
    window.draw(screen);
    EXPECT_NE(heading.find("Project"), std::string::npos);
    EXPECT_NE(heading.find("±"), std::string::npos);
    const auto button =
        static_cast<int>(window._sidebar.x() + window._sidebar.width() - 3);
    window.mouseDown(button, 0);
    EXPECT_TRUE(project.showsChanges());
    window.draw(screen);
    EXPECT_NE(heading.find("Changes"), std::string::npos);
    window.mouseDown(button, 0);
    EXPECT_FALSE(project.showsChanges());
}

TEST_CASE("find in project lists the matches, Enter opens one, F8 the next") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto type = [&](std::string_view text) {
        for (char c : text) {
            key({Key::Text, c});
        }
    };
    file_watch_test::write(f.project / "a.txt", "x\nneedle here\n");
    file_watch_test::write(f.project / "b.txt", "needle\nand needle\n");
    file_watch_test::write(f.project / "c.md", "needle\n");
    f.core.project().refreshNow();

    key({Key::KeyCombination, 'F', Modifiers::Alt});
    ASSERT_NE(window.popup(), nullptr);
    type("needle");
    key({Key::Tab}); // The file filter
    type("*.txt");
    key({Key::Text, '\n'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_TRUE(f.runUntil([&] {
        return resultsFile(window.currentEditor()->buffer()) != nullptr;
    }));
    auto *editor = window.currentEditor();
    auto *results = resultsFile(editor->buffer());
    ASSERT_NE(results, nullptr);
    EXPECT_EQ(results->results().size(), 3u); // Not the .md file
    EXPECT_NE(editor->buffer().text().find("3 matches in 2 files"),
              std::string::npos);

    // The cursor is on the first result; Enter opens it there.
    key({Key::Text, '\n'});
    EXPECT_EQ(window.currentEditor()->path(), f.project / "a.txt");
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(0, 1));

    key({Key::F8});
    EXPECT_EQ(window.currentEditor()->path(), f.project / "b.txt");
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(0, 0));
    key({Key::F8});
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(4, 1));
    key({Key::F8, {}, Modifiers::Shift});
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(0, 0));

    // A line added above a result: the result moves with it.
    auto a = f.core.files().find(f.project / "a.txt");
    ASSERT_NE(a, nullptr);
    insert(Cursor{*a, 0, 0}, FString{"new\n"});
    key({Key::F8, {}, Modifiers::Shift}); // Back to a.txt's result
    EXPECT_EQ(window.currentEditor()->path(), f.project / "a.txt");
    EXPECT_EQ(window.currentEditor()->cursor().pos(), Position(0, 2));
}

TEST_CASE("the same find in project again shows its results on top") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "x\nneedle here\n");
    f.core.project().refreshNow();
    auto find = [&] {
        findInProject(window._env, ProjectSearch{"needle", {}, {}});
        return f.runUntil([&] {
            auto *results = resultsFile(window.currentEditor()->buffer());
            return results && results->results().size() == 1;
        });
    };
    ASSERT_EQ(find(), true);
    key({Key::Text, '\n'}); // To the result
    EXPECT_EQ(window.currentEditor()->path(), f.project / "a.txt");

    // Already open, and found again: back in the editor, on the result.
    EXPECT_TRUE(find());
    auto *editor = window.currentEditor();
    ASSERT_NE(resultsFile(editor->buffer()), nullptr);
    EXPECT_EQ(editor->cursor().y(), resultsFile(editor->buffer())->lineOf(0));
}

TEST_CASE("F12 without a language server finds the word in the project") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    file_watch_test::write(f.project / "a.txt", "call draw(x)\nredraw\n");
    file_watch_test::write(f.project / "b.txt", "Draw draw\n");
    f.core.project().refreshNow();
    window.open(f.project / "a.txt");
    auto *editor = window.currentEditor();
    editor->cursor({editor->buffer(), 6, 0}); // In "draw"
    EXPECT_EQ(wordUnderCursor(*editor), "draw");

    window._env->key({Key::F12});
    window.keyPress(window._env);
    EXPECT_TRUE(f.runUntil([&] {
        return resultsFile(window.currentEditor()->buffer()) != nullptr;
    }));
    // Whole word and case: not "redraw", not "Draw".
    auto *results = resultsFile(window.currentEditor()->buffer());
    ASSERT_NE(results, nullptr);
    EXPECT_EQ(results->results().size(), 2u);
}

TEST_CASE("toggle_vertical_movement is kept in the global settings") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto *editor = window.currentEditor();
    ASSERT_EQ(editor->verticalByColumn(), true);
    StandardCommands::get()
        .namedCommands.at("toggle_vertical_movement")
        .f(window._env);
    EXPECT_FALSE(editor->verticalByColumn());
    const auto global = globalSettingsPath();
    EXPECT_EQ(Json::LoadFile(global.string())["vertical_movement"].string(),
              "character");
    // Read again (the file is watched): it stays.
    EXPECT_TRUE(f.runUntil([&] {
        return f.core.project().settings().verticalMovement == "character";
    }));
    f.runFor(std::chrono::milliseconds{200});
    EXPECT_FALSE(editor->verticalByColumn());

    StandardCommands::get()
        .namedCommands.at("toggle_vertical_movement")
        .f(window._env);
    EXPECT_EQ(Json::LoadFile(global.string())["vertical_movement"].string(),
              "column");
}

TEST_CASE("select_target lists the current file's targets first") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    const auto build = f.project / "build" / "default";
    const auto reply = build / ".cmake/api/v1/reply";
    std::filesystem::create_directories(reply);
    file_watch_test::write(build / "CMakeCache.txt", "");
    file_watch_test::write(
        reply / "index-1.json",
        R"({"objects": [{"kind": "codemodel", "jsonFile": "cm.json"}]})");
    file_watch_test::write(reply / "cm.json",
                           R"({"paths": {"source": ")" + f.project.string() +
                               R"("}, "configurations": [{"name": "Debug",
        "targets": [{"name": "app", "jsonFile": "app.json"},
                    {"name": "zed", "jsonFile": "zed.json"}]}]})");
    file_watch_test::write(reply / "app.json",
                           R"({"name": "app", "type": "EXECUTABLE",
        "artifacts": [{"path": "app"}], "sources": [{"path": "app.cpp"}]})");
    file_watch_test::write(reply / "zed.json",
                           R"({"name": "zed", "type": "EXECUTABLE",
        "artifacts": [{"path": "zed"}], "sources": [{"path": "zed.cpp"}]})");
    file_watch_test::write(f.project / "zed.cpp", "int main() {}\n");
    auto &project = f.core.project();
    project.refreshRunTargets();
    EXPECT_TRUE(f.runUntil([&] { return project.runTargets().find("zed"); }));
    window.open(f.project / "zed.cpp");

    StandardCommands::get().namedCommands.at("select_target").f(window._env);
    ASSERT_NE(window._choice, nullptr);
    const auto shown = window._choice->shownValues();
    ASSERT_EQ(shown.size(), 2u);
    EXPECT_EQ(shown.at(0), "zed"); // Its file is open
    EXPECT_EQ(shown.at(1), "app");
}

TEST_CASE("results that come in later keep the cursor where it is") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto first = std::vector<SearchResult>{
        {f.project / "a.txt", 0, 0, 1, "a"},
        {f.project / "a.txt", 3, 0, 1, "a"},
    };
    updateResults(window._env, "Find: a", "so far", first, f.project);
    auto *editor = window.currentEditor();
    auto *file = resultsFile(editor->buffer());
    ASSERT_NE(file, nullptr);
    EXPECT_EQ(editor->cursor().y(), file->lineOf(0)); // The first result
    editor->cursor({editor->buffer(), 0, file->lineOf(1)});

    auto more = first;
    more.push_back({f.project / "b.txt", 0, 0, 1, "a"});
    updateResults(window._env, "Find: a", "done", more, f.project);
    EXPECT_TRUE(&window.currentEditor()->buffer() == &editor->buffer());
    EXPECT_EQ(resultsFile(editor->buffer())->results().size(), 3u);
    EXPECT_EQ(editor->cursor().y(), file->lineOf(1)); // Still there
    EXPECT_EQ(std::string{editor->buffer().lineAt(0)}, "done");
}

TEST_CASE("replace: Enter one at a time, Alt+A all, with regex groups") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    window.resize(80, 20);
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto type = [&](std::string_view text) {
        for (char c : text) {
            key({Key::Text, c});
        }
    };
    file_watch_test::write(f.project / "a.txt", "a a\na\n");
    window.open(f.project / "a.txt");
    auto &buffer = window.currentEditor()->buffer();

    StandardCommands::get().namedCommands.at("replace").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    type("a");
    key({Key::Tab}); // The replacement
    type("bb");
    key({Key::Text, '\n'}); // One
    EXPECT_EQ(buffer.text(), "bb a\na\n");
    key({Key::Text, '\n'}); // The next one
    EXPECT_EQ(buffer.text(), "bb bb\na\n");
    key({Key::KeyCombination, 'A', Modifiers::Alt}); // The rest
    EXPECT_EQ(buffer.text(), "bb bb\nbb\n");
    key({Key::Escape});

    // A regex with groups.
    buffer.text(std::string{"x=1, y=22\n"});
    StandardCommands::get().namedCommands.at("replace").f(window._env);
    // The last query and replacement are there: empty them.
    for (int i = 0; i < 4; ++i) {
        key({Key::Backspace});
    }
    key({Key::KeyCombination, 'R', Modifiers::Alt});
    type("(\\w)=(\\d+)");
    key({Key::Tab});
    for (int i = 0; i < 4; ++i) {
        key({Key::Backspace});
    }
    type("$2:$1");
    key({Key::KeyCombination, 'A', Modifiers::Alt});
    EXPECT_EQ(buffer.text(), "1:x, 22:y\n");
    key({Key::Escape});
}

TEST_CASE("replace in a results view replaces in the files of the results") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto type = [&](std::string_view text) {
        for (char c : text) {
            key({Key::Text, c});
        }
    };
    file_watch_test::write(f.project / "a.txt", "x=1\n");
    file_watch_test::write(f.project / "b.txt", "y=2 z=3\n");
    f.core.project().refreshNow();
    auto options = SearchOptions{};
    options.regex = true;
    findInProject(window._env, ProjectSearch{"(\\w)=(\\d)", options, {}});
    EXPECT_TRUE(f.runUntil([&] {
        auto *file = resultsFile(window.currentEditor()->buffer());
        return file && file->results().size() == 3;
    }));

    StandardCommands::get().namedCommands.at("replace").f(window._env);
    ASSERT_NE(window.popup(), nullptr);
    type("$2$1");
    key({Key::Text, '\n'});
    EXPECT_EQ(window.popup(), nullptr);
    EXPECT_EQ(f.core.files().find(f.project / "a.txt")->text(), "1x\n");
    EXPECT_EQ(f.core.files().find(f.project / "b.txt")->text(), "2y 3z\n");
    EXPECT_NE(std::string{window._statusMessage}.find("replaced 3 in 2 files"),
              std::string::npos);
}

TEST_CASE("Alt+Up and Alt+Down in the find bar go through earlier queries") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto search = [&](std::string_view text) {
        key({Key::KeyCombination, 'F', Modifiers::Ctrl});
        auto *bar = dynamic_cast<FindBar *>(window.popup()->content());
        while (!bar->query().empty()) {
            key({Key::Backspace});
        }
        for (char c : text) {
            key({Key::Text, c});
        }
        key({Key::Escape});
    };
    file_watch_test::write(f.project / "a.txt", "one two three\n");
    window.open(f.project / "a.txt");
    search("one");
    search("two");
    search("three");

    key({Key::KeyCombination, 'F', Modifiers::Ctrl});
    auto *bar = dynamic_cast<FindBar *>(window.popup()->content());
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->query(), "three"); // The last one
    key({Key::Right});                // After it, not replacing it
    key({Key::Text, 'x'});            // Typed: "threex"
    key({Key::Up, {}, Modifiers::Alt});
    EXPECT_EQ(bar->query(), "three");
    key({Key::Up, {}, Modifiers::Alt});
    EXPECT_EQ(bar->query(), "two");
    key({Key::Up, {}, Modifiers::Alt});
    key({Key::Up, {}, Modifiers::Alt}); // Stays at the oldest
    EXPECT_EQ(bar->query(), "one");
    key({Key::Down, {}, Modifiers::Alt});
    key({Key::Down, {}, Modifiers::Alt});
    key({Key::Down, {}, Modifiers::Alt});
    EXPECT_EQ(bar->query(), "threex"); // What was typed
    key({Key::Escape});
}

TEST_CASE("the lines changed since HEAD get signs, also after a save") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        if (runner->run({arguments, f.project}).exitCode) {
            throw std::runtime_error("git failed");
        }
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    file_watch_test::write(f.project / "a.txt", "1\n2\n3\n");
    git({"add", "a.txt"});
    git({"commit", "-q", "-m", "base"});
    file_watch_test::write(f.project / "a.txt", "1\nTWO\n3\n");

    window.open(f.project / "a.txt");
    auto &buffer = window.currentEditor()->buffer();
    auto signs = [&](std::string_view source) {
        auto lines = std::vector<size_t>{};
        for (auto &d : buffer.diagnostics().list()) {
            if (d.source == source) {
                lines.push_back(static_cast<size_t>(d.range.begin.y()));
            }
        }
        return lines;
    };
    EXPECT_TRUE(f.runUntil([&] { return signs("git-modified").size() == 1; }));
    EXPECT_EQ(signs("git-modified").at(0), 1u);

    // Typed and saved: a line added at the end.
    insert(buffer.end(), FString{"four\n"});
    ASSERT_EQ(buffer.save(), true);
    EXPECT_TRUE(f.runUntil([&] { return signs("git-added").size() == 1; }));
    EXPECT_EQ(signs("git-added").at(0), 3u);

    // Committed: no signs.
    git({"commit", "-q", "-am", "next"});
    EXPECT_TRUE(f.runUntil([&] {
        return signs("git-added").empty() && signs("git-modified").empty();
    }));
}

TEST_CASE("git blame of the cursor's line in the status line, if it fits") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto runner = createCommandRunner();
    auto git = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        if (runner->run({arguments, f.project}).exitCode) {
            throw std::runtime_error("git failed");
        }
    };
    git({"init", "-q"});
    git({"config", "user.name", "Test"});
    git({"config", "user.email", "test@example.com"});
    git({"config", "commit.gpgsign", "false"});
    file_watch_test::write(f.project / "a.txt", "1\n2\n");
    git({"add", "a.txt"});
    git({"commit", "-q", "-m", "the base"});
    window.open(f.project / "a.txt");

    auto status = std::string{};
    screen.mock_cursorStyle_1.nice();
    screen.mock_cursor_2.nice();
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t, size_t y, FStringView text) {
        if (y == window.height() - 1) {
            status += static_cast<std::string>(FString{text});
        }
    });
    auto draw = [&] {
        status.clear();
        window._statusMessage = {};
        window.draw(screen);
        return status;
    };
    window.resize(100, 20);
    EXPECT_EQ(draw().find("the base"), std::string::npos); // Off by default

    StandardCommands::get().namedCommands.at("toggle_git_blame").f(window._env);
    EXPECT_TRUE(f.runUntil([&] {
        return draw().find("Test, ") != std::string::npos &&
               status.find(": the base") != std::string::npos;
    }));

    // Changed and not saved: the lines would not match.
    insert(window.currentEditor()->buffer().begin(), FString{"x"});
    EXPECT_EQ(draw().find("the base"), std::string::npos);

    // Too narrow: not shown.
    window.currentEditor()->buffer().save();
    window.resize(30, 20);
    f.runFor(std::chrono::milliseconds{300});
    EXPECT_EQ(draw().find("Test, "), std::string::npos);
    window.resize(100, 20);
    EXPECT_TRUE(f.runUntil(
        [&] { return draw().find("not committed yet") != std::string::npos; }));
}

TEST_CASE("Alt+B sets bookmarks, Alt+N and Alt+P go through them") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "0\n1\n2\n3\n4\n");
    window.open(f.project / "a.txt");
    auto *editor = window.currentEditor();
    auto line = [&] { return editor->cursor().y(); };
    editor->cursor({editor->buffer(), 0, 1});
    key({Key::KeyCombination, 'B', Modifiers::Alt});
    editor->cursor({editor->buffer(), 0, 3});
    key({Key::KeyCombination, 'B', Modifiers::Alt});
    editor->cursor({editor->buffer(), 0, 0});

    key({Key::KeyCombination, 'N', Modifiers::Alt});
    EXPECT_EQ(line(), 1u);
    key({Key::KeyCombination, 'N', Modifiers::Alt});
    EXPECT_EQ(line(), 3u);
    key({Key::KeyCombination, 'N', Modifiers::Alt}); // Around the end
    EXPECT_EQ(line(), 1u);
    key({Key::KeyCombination, 'P', Modifiers::Alt});
    EXPECT_EQ(line(), 3u);

    // Off again on line 3: only line 1 is left.
    key({Key::KeyCombination, 'B', Modifiers::Alt});
    key({Key::KeyCombination, 'N', Modifiers::Alt});
    EXPECT_EQ(line(), 1u);
    key({Key::KeyCombination, 'N', Modifiers::Alt});
    EXPECT_EQ(line(), 1u);
}

TEST_CASE("the wheel scrolls wheel_lines a step, and moves popup lists") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    window.resize(80, 20);
    auto text = std::string{};
    for (int i = 0; i < 100; ++i) {
        text += std::to_string(i) + "\n";
    }
    file_watch_test::write(f.project / "a.txt", text);
    file_watch_test::write(f.project / ".medit.json", R"({"wheel_lines": 5})");
    f.core.project().refreshNow();
    window.open(f.project / "a.txt");
    auto *editor = window.currentEditor();
    const auto x = static_cast<int>(editor->x() + 5);
    const auto y = static_cast<int>(editor->y() + 3);
    window.mouseWheel(x, y, -2); // Two steps down
    EXPECT_EQ(editor->bufferView().yScroll(), 10u);
    window.mouseWheel(x, y, 1);
    EXPECT_EQ(editor->bufferView().yScroll(), 5u);
    // A finger's drag: exactly its lines, not steps of wheel_lines
    window.mouseWheel(x, y, -3, -3);
    EXPECT_EQ(editor->bufferView().yScroll(), 8u);

    // In the palette: the selection moves a row a step.
    window._env->key({Key::KeyCombination, 'P', Modifiers::Ctrl});
    window.keyPress(window._env);
    ASSERT_NE(window.popup(), nullptr);
    window.mouseWheel(x, y, -2);
    EXPECT_EQ(window._commandPalette->list().current(), 2u);
    window.mouseWheel(x, y, 1);
    EXPECT_EQ(window._commandPalette->list().current(), 1u);
}

TEST_CASE("closing a split's last buffer closes the split, not medit") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    window.resize(80, 20);
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    file_watch_test::write(f.project / "a.txt", "a\n");
    window.open(f.project / "a.txt");
    StandardCommands::get().namedCommands.at("split_editor").f(window._env);
    ASSERT_EQ(window.editors().size(), 2u);
    // Into the new split (the last one).
    window._currentEditor = 1;
    window._inputFocus = window.editors().at(1).get();
    EXPECT_EQ(window.currentEditor(), window.editors().at(1).get());

    // Ctrl+W: its only buffer; nothing before it, so the split closes.
    medit::main::shouldQuit = false;
    key({Key::KeyCombination, 'W', Modifiers::Ctrl});
    EXPECT_FALSE(medit::main::shouldQuit);
    ASSERT_EQ(window.editors().size(), 1u);
    EXPECT_EQ(window.currentEditor(), window.editors().at(0).get());
    EXPECT_EQ(window.currentEditor()->buffer().text(), "a\n");
    key({Key::Text, 'j'}); // Keys go on to the split that is left.

    // close_split: the other split; with only one, it says so.
    StandardCommands::get().namedCommands.at("split_editor").f(window._env);
    ASSERT_EQ(window.editors().size(), 2u);
    StandardCommands::get().namedCommands.at("close_split").f(window._env);
    EXPECT_EQ(window.editors().size(), 1u);
    StandardCommands::get().namedCommands.at("close_split").f(window._env);
    EXPECT_EQ(window.editors().size(), 1u);
    EXPECT_NE(std::string{window._statusMessage}.find("no other split"),
              std::string::npos);
    EXPECT_FALSE(medit::main::shouldQuit);
}

TEST_CASE("Ctrl+Z in normal mode undoes a command, the cursor shows the mode") {
    file_watch_test::Fixture f;
    MockScreen screen;
    screen.mock_palette_1.expectNum(1);
    screen.mock_title_1.nice();
    auto window = MainWindow{f.core, screen, f.context};
    unsubscribeToLog();
    auto key = [&](KeyEvent event) {
        window._env->key(event);
        window.keyPress(window._env);
    };
    auto type = [&](std::string_view text) {
        for (char c : text) {
            key({Key::Text, c});
        }
    };
    file_watch_test::write(f.project / "a.txt", "one two\n");
    window.open(f.project / "a.txt");
    auto *editor = window.currentEditor();
    auto &buffer = editor->buffer();
    auto style = [&] { return editor->mode().cursorStyle(); };
    EXPECT_TRUE(style() == CursorStyle::Block);

    // r waits for its character with an underline.
    key({Key::Text, 'r'});
    EXPECT_TRUE(style() == CursorStyle::Underline);
    key({Key::Text, 'X'});
    EXPECT_TRUE(style() == CursorStyle::Block);
    EXPECT_EQ(buffer.text(), "Xne two\n");
    // A character beyond ASCII, also with a count.
    key({Key::Text, '2'});
    key({Key::Text, 'r'});
    key({Key::Text, Utf8Char{"å"}});
    EXPECT_EQ(buffer.text(), "ååe two\n");
    // f finds it too.
    key({Key::Text, '0'});
    key({Key::Text, 'f'});
    key({Key::Text, Utf8Char{"å"}});
    EXPECT_EQ(editor->cursor().x(), 1u);
    key({Key::Text, 'u'});
    key({Key::Text, '0'});
    EXPECT_EQ(buffer.text(), "Xne two\n");

    // cw...<esc> is one command: Ctrl+Z undoes all of it, as u.
    key({Key::Text, 'w'});
    type("cw");
    EXPECT_TRUE(style() == CursorStyle::Beam);
    type("abc");
    key({Key::Escape});
    EXPECT_EQ(buffer.text(), "Xne abc\n");
    key({Key::KeyCombination, 'Z', Modifiers::Ctrl});
    EXPECT_EQ(buffer.text(), "Xne two\n");
    key({Key::KeyCombination, 'Y', Modifiers::Ctrl}); // As Ctrl+R
    EXPECT_EQ(buffer.text(), "Xne abc\n");

    // In insert mode Ctrl+Z goes back a smaller step.
    type("A!?");
    key({Key::KeyCombination, 'Z', Modifiers::Ctrl});
    EXPECT_EQ(buffer.text(), "Xne abc!\n");
    key({Key::Escape});
}

TEST_SUIT_END
