
#include "standardcommands.h"
#include "core/coreenvironment.h"
#include "core/os.h"
#include "core/registers.h"
#include "files/diskcheck.h"
#include "files/project.h"
#include "main.h"
#include "modes/insertmode.h"
#include "modes/normalmode.h"
#include "modes/visualmode.h"
#include "navigation/inavigation.h"
#include "plugin/build.h"
#include "plugin/idebugger.h"
#include "plugin/run.h"
#include "plugin/rundebug.h"
#include "saveinteraction.h"
#include "script/ienvironment.h"
#include "script/indent.h"
#include "syntax/palette.h"
#include "text/cursorops.h"
#include "text/cursorrange.h"
#include "text/cursorrangeops.h"
#include "text/fstring.h"
#include "text/utf8caseconversion.h"
#include "text/utf8charops.h"
#include "togglecomments.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>

int numRepeats(std::shared_ptr<IEnvironment> env) {
    return env->editor().mode().repetitions();
}

namespace {
StandardCommands create() {

#define DEF(name)                                                              \
    commands.namedCommands[#name] =                                            \
        commands.name = [=](StandardCommands::EnvPtrT env)

// Repeat the command specified number of times
#define REPEAT                                                                 \
    size_t NUM_REPEATS = numRepeats(env);                                      \
    for (size_t i = 0; i < NUM_REPEATS; ++i)

// Repeat minus one time
#define REPEAT_M1                                                              \
    size_t NUM_REPEATS = numRepeats(env);                                      \
    for (size_t i = 1; i < NUM_REPEATS; ++i)

    StandardCommands commands{};
    DEF(left) {
        auto &e = env->editor();
        e.cursor(::left(e.cursor()));
    };
    DEF(right) {
        auto &e = env->editor();
        e.cursor(::right(e.cursor()));
    };
    DEF(up) {
        auto &e = env->editor();
        e.cursor(e.moveVertically(e.rawCursor(), -1));
    };
    DEF(down) {
        auto &e = env->editor();
        e.cursor(e.moveVertically(e.rawCursor(), 1));
    };
    DEF(home) {
        auto &e = env->editor();
        e.cursor(::home(e.cursor()));
    };
    DEF(end) {
        auto &e = env->editor();
        e.cursor(::end(e.cursor()));
    };

    DEF(page_up) {
        auto &e = env->editor();
        auto c = e.cursor();

        for (size_t i = 0; i < 10; ++i) {
            c = ::up(c);
        }
        e.cursor(c);
    };
    DEF(page_down) {
        auto &e = env->editor();
        auto c = e.cursor();
        for (size_t i = 0; i < 10; ++i) {
            c = ::down(c);
        }
        e.cursor(c);
    };

    DEF(switch_header) {
        auto path = env->project().findSwitchHeader(env->editor().path());
        if (!path.empty()) {
            env->standardCommands().open(env, path, std::nullopt, std::nullopt);
        }
    };

    // ------- Edit ----------

    DEF(yank_line) {
        auto &e = env->editor();
        auto cursor = e.cursor();

        auto &lines = e.buffer().lines();
        auto repeats = e.mode().repetitions();
        auto str = std::string{};

        for (size_t i = cursor.y();
             i < std::min(cursor.y() + repeats, lines.size());
             ++i) {
            auto line = lines.at(i);
            str += line + "\n";
        }
        str.pop_back();
        env->registers().save(standardRegister, str, true);
        env->editor().clearSelection();
    };

    DEF(delete_line) {
        env->standardCommands().yank_line(env);

        auto &e = env->editor();
        auto cursor = e.cursor();
        REPEAT {
            deleteLine(e.cursor());
        }
        e.cursor({e.buffer(), cursor.x(), cursor.y()});
    };

    DEF(clear_line) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto line = e.buffer().lineAt(cursor.y());
        env->registers().save(standardRegister, std::string{line}, true);
        auto range = CursorRange{home(cursor), end(cursor)};
        erase(range);
    };

    DEF(insert) {
        auto &e = env->editor();
        auto event = env->key();
        e.cursor(insert(event.symbol, e.cursor()));
    };

    DEF(split) {
        auto &e = env->editor();
        e.cursor(split(e.cursor()));
    };

    DEF(yank) {
        auto &e = env->editor();
        auto selection = e.selection();
        if (selection.empty()) {
            env->registers().save(standardRegister,
                                  content(e.cursor()).toString());
        }
        else {
            env->registers().save(standardRegister, toString(selection));
        }

        e.cursor(selection.begin(), true);
    };

    DEF(yank_block) {
        // Used in visual block
        // Maybe find some way to merge this with "yank"
        auto &e = env->editor();
        auto selection = e.selection();
        if (selection.empty()) {
            env->registers().save(
                standardRegister, content(e.cursor()).toString(), true);
        }
        else {
            auto str = toString(selection);
            if (str.empty()) {
                return;
            }
            if (str.back() == '\n') {
                str.pop_back();
            }
            env->registers().save(standardRegister, toString(selection), true);
        }

        e.cursor(selection.begin(), true);
    };

    DEF(backspace) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        e.cursor(erase(cursor));
    };

    DEF(erase) {
        auto &e = env->editor();
        auto selection = e.selection();
        if (selection.empty()) {
            auto str = std::string{};

            REPEAT {
                auto cursor = e.cursor();
                if (cursor.x() == 0) {
                    break;
                }
                str = std::string{content(left(cursor)).toString()} + str;
                e.cursor(erase(cursor));
            }
            env->registers().save(standardRegister, str);
        }
        else {
            env->registers().save(standardRegister, toString(selection));
            e.cursor(erase(selection), true);
        }
    };

    DEF(erase_after) {
        auto &e = env->editor();
        auto selection = e.selection();
        if (selection.empty()) {
            auto str = std::string{};

            REPEAT {
                str += content(e.cursor());
                e.cursor(erase(right(e.cursor())));
            }
            env->registers().save(standardRegister, str);
        }
        else {
            env->registers().save(standardRegister, toString(selection));
            e.cursor(erase(selection), true);
        }
    };

    DEF(erase_before_word) {
        // Mostly for ctrl+backspace
        auto &e = env->editor();
        auto selection = e.selection();
        if (selection.empty()) {
            auto str = std::string{};

            REPEAT {
                auto begin = wordBegin(e.cursor());
                auto range = CursorRange{begin, e.cursor()};
                str = toString(selection) + str;
                e.cursor(erase(range));
            };
            env->registers().save(standardRegister, str);
        }
        else {
            env->registers().save(standardRegister, toString(selection));
            e.cursor(erase(selection), true);
        }
    };

    DEF(delete_until_end_of_line) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto end = cursor;

        REPEAT_M1 {
            end.y(end.y() + 1);
        }

        end = ::end(end);
        env->registers().save(standardRegister, toString({cursor, end}));
        erase({cursor, end});
    };

    DEF(change_until_end_of_line) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto end = cursor;

        REPEAT_M1 {
            end.y(end.y() + 1);
        }

        env->standardCommands().insert_mode(env);

        end = ::end(end);
        env->registers().save(standardRegister, toString({cursor, end}));
        erase({cursor, end});
    };

    DEF(delete_word) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto end = cursor;

        if (numRepeats(env) == 1) {

            end = nextWord(cursor, false);
        }

        else {
            REPEAT {
                end = nextWord(end, true);
            }
        }

        env->registers().save(standardRegister, toString({cursor, end}));
        erase({cursor, end});
    };

    DEF(change_word) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto end = cursor;

        end = right(wordEnd(cursor), false);
        if (end.y() != cursor.y()) {
            // Specific vim behaviour for the first time
            end = cursor;
        }
        REPEAT_M1 {
            end = right(wordEnd(end));
        }

        env->registers().save(standardRegister, toString({cursor, end}));
        erase({cursor, end});

        env->standardCommands().insert_mode(env);
    };

    DEF(paste_before) {
        auto str = env->registers().load(standardRegister);
        REPEAT {
            auto cursor = env->editor().cursor();
            if (str.isLine) {
                insert({cursor.buffer(), 0, cursor.y()}, str.value + '\n');
            }
            else {
                auto ss = std::istringstream{str.value};
                cursor = insert(cursor, str.value);
                env->editor().cursor(left(cursor));
            }
        }
    };

    DEF(paste) {
        auto str = env->registers().load(standardRegister);
        auto cursor = env->editor().cursor();
        REPEAT {
            if (str.isLine) {
                insert({cursor.buffer(), Cursor::max, cursor.y()},
                       '\n' + str.value);
            }
            else {
                auto ss = std::istringstream{str.value};
                cursor = right(cursor, false);
                cursor = insert(cursor, str.value);
                env->editor().cursor(cursor);
            }
        }

        if (str.isLine) {
            cursor.y(cursor.y() + 1);
            env->editor().cursor(cursor);
        }
    };
    DEF(join) {
        auto &e = env->editor();
        e.cursor(join(e.cursor()));
    };

    DEF(convert_to_upper) {
        auto &e = env->editor();
        auto sel = e.selection();
        if (sel.empty()) {
            return;
        }
        auto text = toUpper(content(sel));
        replace(sel, text);
    };
    DEF(convert_to_lower) {
        auto &e = env->editor();
        auto sel = e.selection();
        if (sel.empty()) {
            return;
        }
        auto text = toLower(content(sel));
        replace(sel, text);
    };
    DEF(toggle_case) {
        auto &e = env->editor();
        auto sel = e.selection();
        if (sel.empty()) {
            return;
        }
        auto text = toggleCase(content(sel));
        replace(sel, text);
    };

    DEF(format) {
        auto &e = env->editor();
        if (e.file() && e.file()->isReadOnly()) {
            return; // Nothing to format or save; save says why.
        }
        env->mainWindow().format();
        if (!e.save() && checkDisk(e.buffer()) != DiskState::InSync) {
            showDiskConflict(env, e.buffer());
        }
    };
    DEF(save) {
        env->editor().mode(createNormalMode());
        saveInteraction(env);
    };
    DEF(save_overwrite) {
        auto &e = env->editor();
        e.mode(createNormalMode());
        if (!e.file() || e.file()->isReadOnly()) {
            saveInteraction(env);
            return;
        }
        const auto path = e.file()->path().string();
        if (!e.buffer().save(true)) {
            env->mainWindow().saveFailed(path, "could not write");
            env->statusMessage(
                FString{"Could not save " + path, Palette::error});
            return;
        }
        env->mainWindow().saved(path);
        env->statusMessage(FString{"Saved to " + path});
    };
    DEF(project_files_git) {
        env->project().source(FileSourceKind::Git);
        env->statusMessage(FString{"Project files: the files in Git"});
    };
    DEF(project_files_changed) {
        env->project().source(FileSourceKind::Changed);
        env->statusMessage(FString{
            "Project files: the files changed in Git (opening shows the "
            "diff)"});
    };
    DEF(project_files_directory) {
        env->project().source(FileSourceKind::Directory);
        env->statusMessage(
            FString{"Project files: all files in the directory"});
    };
    // Enter in normal mode: read-only views (a git log) open what is under the
    // cursor, other buffers move down.
    DEF(follow_or_down) {
        auto &e = env->editor();
        if (e.file() && e.file()->isReadOnly()) {
            for (auto &navigation : env->core().plugins().get<INavigation>()) {
                if (navigation->gotoSymbol(env)) {
                    return;
                }
            }
        }
        e.cursor(::down(e.cursor()));
    };
    // A file with characters that take other than one column, to check the
    // layout: wide characters, tabs, combining marks, emoji, long lines.
    DEF(open_character_test) {
        const auto path =
            std::filesystem::temp_directory_path() / "medit-character-test.txt";
        if (!env->core().files().find(path)) {
            // Not open: written fresh. Open: shown as it is, with any edits.
            auto file = std::ofstream{path, std::ios::binary};
            file
                << "Character test: wide characters, tabs and other columns\n"
                   "\n"
                   "ASCII:      The quick brown fox jumps over the lazy dog.\n"
                   "Latin:      Räksmörgås, crème brûlée, Ærøskøbing\n"
                   "Combining:  e\xcc\x81 a\xcc\x88 o\xcc\x8a (letter + mark)\n"
                   "Japanese:   日本語のテキスト、ひらがなとカタカナ\n"
                   "Chinese:    中文字符测试\n"
                   "Korean:     한국어 텍스트\n"
                   "Fullwidth:  ＡＢＣ１２３！\n"
                   "Emoji:      😀 🚀 ✅ ⭐\n"
                   "Box:        ┌──┬──┐ ⠁⠃⠇ (one column each)\n"
                   "\n"
                   "Tabs (stops every tab_width columns):\n"
                   "\tone tab\n"
                   "\t\ttwo tabs\n"
                   "a\tb\tc\td\n"
                   "ab\tcd\tef\tgh\n"
                   "日本\t語\tx\n"
                   "\t日本語\tafter a tab\n"
                   "\n"
                   "Columns to compare (each block is 10 columns):\n"
                   "0123456789|0123456789|\n"
                   "あいうえお|かきくけこ|\n"
                   "\n"
                   "A long line to wrap: あいうえおかきくけこさしすせそ"
                   "たちつてとなにぬねの\tand\ttabs\tand ASCII text after "
                   "it, then more 日本語 and an emoji 😀 at the end.\n"
                   "\n"
                   "Move with j and k through the lines above to see how the "
                   "column is kept (toggle_vertical_movement switches).\n";
        }
        env->mainWindow().open(path);
    };
    DEF(reload_file) {
        auto &e = env->editor();
        auto *file = e.file();
        if (!file) {
            return;
        }
        const auto name = file->path().filename().string();
        if (!file->readDisk()) {
            env->statusMessage(
                FString{"Cannot read " + name + " from disk", Palette::error});
            return;
        }
        const auto hadChanges = e.buffer().isChanged();
        e.buffer().load();
        env->statusMessage(
            FString{"Reloaded " + name +
                    (hadChanges ? " (undo to get your changes back)" : "")});
    };
    // DEF(copy) {
    //     env->mainWindow().copy(false);
    // };
    // DEF(cut) {
    //     env->mainWindow().copy(true);
    // };
    DEF(copy_indentation) {
        auto &e = env->editor();
        e.cursor(copyIndentation(e.cursor()));
    };
    DEF(close_brace) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        if (cursor.x() == 0 || cursor.y() == 0) {
            e.cursor(insert('}', cursor));
            return;
        }

        // Moved to the matching {'s indentation only as the first thing on
        // its line: not after text ("int a; }").
        const auto &line = cursor.buffer().lineAt(cursor.y());
        for (size_t x = 0; x < cursor.x() && x < line.size(); ++x) {
            if (!isSpace(line.at(x).c)) {
                e.cursor(insert('}', cursor));
                return;
            }
        }
        auto left = matchingLeft(cursor, '{', '}', true);
        if (!left) {
            e.cursor(insert('}', cursor));
            return;
        }
        auto indentationLeft = ::indentation(*left);
        auto currentIndentation = ::indentation(cursor);
        auto lineStart = ::home(cursor);
        auto indentationStop = lineStart;
        for (size_t i = 0; i < currentIndentation.size(); ++i) {
            indentationStop = right(indentationStop);
        }
        erase(CursorRange{lineStart, indentationStop});
        cursor = insert(lineStart, indentationLeft);
        e.cursor(insert('}', cursor));
    };
    DEF(undo) {
        env->editor().undo();
    };
    DEF(undo_major) {
        env->editor().undoMajor();
    };
    DEF(redo) {
        env->editor().redo();
    };
    DEF(build) {
        ::build(env);
    };
    DEF(configure) {
        ::configure(env);
    };
    DEF(test) {
        ::test(env);
    };
    DEF(test_current) {
        // Build first: the test should run what was just edited.
        ::build(env, [weakEnv = std::weak_ptr{env}](bool succeeded) {
            if (auto env = weakEnv.lock(); env && succeeded) {
                ::testCurrent(env);
            }
        });
    };
    DEF(run) {
        // Run only after a successful build. A weak reference, so a build in
        // progress does not keep a closed window alive.
        ::build(env, [weakEnv = std::weak_ptr{env}](bool succeeded) {
            auto env = weakEnv.lock();
            if (!env) {
                return;
            }
            if (succeeded) {
                ::run(env, false);
            }
            else {
                env->statusMessage(FString{"build failed, not running"});
            }
        });
    };
    DEF(insert_mode) {
        env->editor().mode(createInsertMode());
    };
    DEF(insert_at_beginning) {
        auto &e = env->editor();
        e.mode(createInsertMode());
        e.cursor(firstNonSpaceOnLine(e.cursor()));
    };
    DEF(normal_mode) {
        env->editor().mode(createNormalMode());
    };
    DEF(visual_mode) {
        env->editor().mode(createVisualMode());
    };
    DEF(visual_block_mode) {
        env->editor().mode(createVisualMode(true));
    };
    DEF(toggle_visual_end) {
        auto &editor = env->editor();
        auto anchor = editor.selectionAnchor();
        if (!anchor) {
            return;
        }
        auto cursor = editor.cursor();
        editor.selectionAnchor(cursor);
        editor.cursor(*anchor);
    };

    DEF(toggle_comment) {
        ::toggleComments(env);
    };
    DEF(quit) {
        quitMedit(env->context());
    };

    DEF(close_buffer) {
        auto &editor = env->editor();
        if (!editor.closeBuffer()) {
            // Nothing before it: the split closes, or medit if it was the
            // only one.
            if (env->mainWindow().closeEditor(editor)) {
                return;
            }
            env->statusMessage(FString{"closing editor..."});
            quitMedit(env->context());
            return;
        }
        env->mainWindow().updateTitle();
    };

    DEF(reveal_file_in_explorer) {
        revealInExplorer(env->editor().file()->path());
    };

    DEF(indent) {
        indent(env);
    };
    DEF(deindent) {
        deindent(env);
    };

    // -----------------------
    DEF(select_word) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto range = CursorRange{cursor, right(wordEnd(cursor))};
        e.selection(range);
    };

    DEF(select_all) {
        auto &e = env->editor();
        e.mode(createVisualMode(true));
        e.selection(all(e.buffer()));
    };

    DEF(new_file) {
        env->editor().buffer(env->core().files().create());
    };

    DEF(select_inner_word) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto range =
            CursorRange{::wordBegin(cursor), ::right(::wordEnd(cursor))};
        e.selection(range);
    };

    DEF(select_inner_paren) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto range = inner(cursor, "(", ")");
        range.endPosition(left(range.end()));
        e.selection(range);
    };

    DEF(select_around_paren) {
        auto &e = env->editor();
        auto cursor = e.cursor();
        auto range = inner(cursor, "(", ")");
        range.beginPosition(left(range.begin()));
        e.selection(range);
    };

    DEF(back) {
        for (bool retry = true; retry;) {
            retry = false;
            auto &window = env->mainWindow();
            auto &list = window.jumpList();
            auto b = list.back();
            if (!b) {
                return;
            }
            if (!window.open(b->path, b->pos.x(), b->pos.y())) {
                retry = true;
            }
        }
    };

    DEF(forward) {
        for (bool retry = true; retry;) {
            retry = false;
            auto &window = env->mainWindow();
            auto &list = window.jumpList();
            auto b = list.forward();
            if (!b) {
                return;
            }
            if (!window.open(b->path, b->pos.x(), b->pos.y())) {
                retry = true;
            }
        }
    };

    // ------------------------

    commands.open = [](StandardCommands::EnvPtrT env,
                       std::filesystem::path path,
                       std::optional<int> x,
                       std::optional<int> y) {
        if (path.empty()) {
            return;
        }
        env->mainWindow().open(path, x, y);
    };

    // --- debugger ----------------------

#define MAP_DEBUG(x, y, ...)                                                   \
    DEF(x) {                                                                   \
        if (env->core().debugger()) {                                          \
            env->core().debugger()->y(__VA_ARGS__);                            \
        }                                                                      \
    };

    DEF(debug_run) {
        if (isDebugging()) {
            debug(env); // Continues.
            return;
        }
        // Build first, like run; debug only what built.
        ::build(env, [weakEnv = std::weak_ptr{env}](bool succeeded) {
            auto env = weakEnv.lock();
            if (!env) {
                return;
            }
            if (succeeded) {
                debug(env);
            }
            else {
                env->statusMessage(FString{"build failed, not debugging"});
            }
        });
    };
    //    MAP_DEBUG(debug_run, run);
    MAP_DEBUG(debug_pause, pause);
    MAP_DEBUG(debug_stop, stop);

    MAP_DEBUG(debug_continue, cont);
    MAP_DEBUG(debug_step_into, stepInto);
    MAP_DEBUG(debug_step_over, stepOver);
    MAP_DEBUG(debug_step_out, stepOut);

    MAP_DEBUG(debug_step_out, stepOut);

    DEF(debug_toggle_breakpoint) {
        ::toggleBreakpoint(env);
    };

#undef MAP_DEBUG
#undef DEF
#undef REPEAT
#undef REPEAT_M1

    // Building blocks for keys, not for the palette.
    commands.keyOnly = {
        "left",        "right",       "up",          "down",
        "home",        "end",         "page_up",     "page_down",
        "insert",      "backspace",   "erase",       "erase_before_word",
        "erase_after", "split",       "close_brace", "copy_indentation",
        "normal_mode", "insert_mode", "escape",      "follow_or_down",
    };
    return commands;
}

} // namespace

StandardCommands &StandardCommands::get() {
    static auto sc = create();
    return sc;
}

std::function<void(StandardCommands::EnvPtrT)> StandardCommands::f(
    const std::string &name) {
    return [this, name](EnvPtrT env) {
        if (auto f = namedCommands.find(name); f != namedCommands.end()) {
            f->second.f(env);
            return;
        }
        env->statusMessage(FString{"no command " + name});
    };
}

void StandardCommands::shortcut(const std::string &name, KeyEvent key) {
    auto &keys = shortcuts[name];
    if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
        keys.push_back(key);
    }
}

std::string StandardCommands::shortcutDescription(
    const std::string &name) const {
    auto found = shortcuts.find(name);
    if (found == shortcuts.end()) {
        return {};
    }
    auto ret = std::string{};
    for (auto &key : found->second) {
        auto text = key.description();
        if (text.empty()) {
            continue;
        }
        if (!ret.empty()) {
            ret += ", ";
        }
        ret += text;
    }
    return ret;
}

void StandardCommands::addCommand(std::string_view name,
                                  std::function<void(EnvPtrT)> f,
                                  void *ref) {
    auto &fs = namedCommands[std::string(name)];
    fs.f = f;
    fs.ref = ref;
}
