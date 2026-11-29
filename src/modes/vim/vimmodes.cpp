#include "modes/vim/vimmodes.h"
#include "modes/insertmode.h"
#include "modes/mode.h"
#include "modes/parentmode.h"
#include "modes/vim/vimengine.h"
#include "modes/vim/vimstate.h"
#include "modes/visualmode.h"
#include "script/ienvironment.h"
#include "script/indent.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "text/fstring.h"
#include "views/editor.h"
#include <optional>

namespace vim {

namespace {

/// Ctrl+Z and Ctrl+Y in normal and visual mode: u and Ctrl+R (in insert mode
/// they undo and redo the smaller steps).
std::optional<Parsed> undoCommand(const KeyEvent &key) {
    if (key.key != Key::KeyCombination || key.modifiers != Modifiers::Ctrl) {
        return std::nullopt;
    }
    auto command = Parsed{};
    if (key.symbol == 'Z') {
        command.command = "u";
        return command;
    }
    if (key.symbol == 'Y') {
        command.command = "<C-r>";
        return command;
    }
    return std::nullopt;
}

/// Normal mode: keys go to medit's shortcuts first (the parent mode), then
/// to the parser; a complete command runs on the engine.
class NormalMode : public IMode {
public:
    bool keyPress(std::shared_ptr<IEnvironment> env) override {
        const auto key = env->key();
        auto &editor = env->editor();
        auto &state = editor.vimState();
        const auto isCtrl = (static_cast<int>(key.modifiers) &
                             static_cast<int>(Modifiers::Ctrl)) != 0;
        // Vim's own Ctrl commands first only if ctrl_keys says so.
        const auto vimFirst = isCtrl && !ctrlShortcutsFirst;
        if (auto undo = undoCommand(key)) {
            // Ctrl+Z and Ctrl+Y as u and Ctrl+R: a whole command at a time.
            state.parser.reset();
            run(env, *undo);
            return true;
        }
        if (!vimFirst && _parent->keyPress(env)) {
            return true;
        }
        const auto status = state.parser.key(key);
        _pending = FString{state.parser.pending()};
        _underline = state.parser.waitsForReplacement();
        if (status == Parser::Status::Done) {
            run(env, state.parser.result());
            return true;
        }
        if (status == Parser::Status::Invalid && vimFirst) {
            return _parent->keyPress(env);
        }
        return status != Parser::Status::Invalid || key.key == Key::Text;
    }

    std::string_view name() const override {
        return "normal";
    }
    void start(Editor &editor) override {
        editor.vimState().parser.mode(ParseMode::Normal);
    }
    void exit(Editor &) override {}
    CursorStyle cursorStyle() const override {
        return _underline ? CursorStyle::Underline : CursorStyle::Block;
    }
    bool isBlockSelection() const override {
        return false;
    }
    FStringView buffer() const override {
        return _pending;
    }
    int repetitions() const override {
        return 1;
    }
    bool shouldSelectPlusOne() const override {
        return false;
    }
    bool isEverythingMajor() const override {
        return true; // Each command is one undo step.
    }

private:
    std::shared_ptr<IMode> _parent = createParentMode();
    FString _pending;
    bool _underline = false; ///< r waits for its character
};

/// Insert mode as medit's, recording what is typed for `.` and counts.
class InsertMode : public IMode {
public:
    bool keyPress(std::shared_ptr<IEnvironment> env) override {
        const auto key = env->key();
        auto &editor = env->editor();
        if (key.key == Key::Escape) {
            finishInsert(editor);
            return true;
        }
        auto &state = editor.vimState();
        if (state.isRecording) {
            state.lastInsert.push_back(key);
        }
        if (state.insertCount > 1) {
            state.insertKeys.push_back(key);
        }
        if ((key.key == Key::Text && key.symbol == '\n') ||
            key.key == Key::Tab) {
            if (key.modifiers == Modifiers::None) {
                // As vim's autoindent; a tab or spaces as the file has.
                typeInInsert(editor, key);
                return true;
            }
        }
        return _inner->keyPress(env);
    }

    std::string_view name() const override {
        return "insert";
    }
    void start(Editor &) override {}
    void exit(Editor &) override {}
    CursorStyle cursorStyle() const override {
        return CursorStyle::Beam;
    }
    bool isBlockSelection() const override {
        return false;
    }
    FStringView buffer() const override {
        return {};
    }
    int repetitions() const override {
        return 1;
    }
    bool shouldSelectPlusOne() const override {
        return true;
    }
    bool isEverythingMajor() const override {
        return false; // The insert is one step, ended by Escape.
    }

private:
    std::shared_ptr<IMode> _inner = createInsertMode();
};

/// Visual mode (v, V): the selection from the anchor to the cursor.
class VisualMode : public IMode {
public:
    explicit VisualMode(bool linewise)
        : _linewise{linewise} {}

    bool keyPress(std::shared_ptr<IEnvironment> env) override {
        const auto key = env->key();
        auto &editor = env->editor();
        auto &state = editor.vimState();
        const auto isCtrl = (static_cast<int>(key.modifiers) &
                             static_cast<int>(Modifiers::Ctrl)) != 0;
        const auto vimFirst = isCtrl && !ctrlShortcutsFirst;
        if (key.key == Key::Tab && key.modifiers == Modifiers::None) {
            state.parser.reset();
            shiftSelection(editor, true);
            return true;
        }
        if (key == KeyEvent{Key::KeyCombination, '\t', Modifiers::Shift}) {
            state.parser.reset();
            shiftSelection(editor, false);
            return true;
        }
        if (auto undo = undoCommand(key)) {
            state.parser.reset();
            editor.clearSelection();
            editor.mode(createVimNormalMode());
            run(env, *undo);
            return true;
        }
        if (!vimFirst && _parent->keyPress(env)) {
            return true;
        }
        const auto status = state.parser.key(key);
        if (status == Parser::Status::Done) {
            runVisual(env, state.parser.result(), _linewise);
            return true;
        }
        if (status == Parser::Status::Invalid && vimFirst) {
            return _parent->keyPress(env);
        }
        return status != Parser::Status::Invalid || key.key == Key::Text;
    }

    std::string_view name() const override {
        // V is called a block in medit (whole lines).
        return _linewise ? "visual block" : "visual";
    }
    void start(Editor &editor) override {
        editor.vimState().parser.mode(ParseMode::Visual);
        editor.selectionAnchor(editor.cursor());
    }
    void exit(Editor &editor) override {
        editor.clearSelection();
    }
    CursorStyle cursorStyle() const override {
        return CursorStyle::Block;
    }
    bool isBlockSelection() const override {
        return _linewise;
    }
    FStringView buffer() const override {
        return {};
    }
    int repetitions() const override {
        return 1;
    }
    bool shouldSelectPlusOne() const override {
        return true; // The cursor may be on the newline (after $, l, j).
    }
    bool isEverythingMajor() const override {
        return true;
    }

private:
    bool _linewise = false;
    std::shared_ptr<IMode> _parent = createParentMode();
};

} // namespace

std::shared_ptr<IMode> createVimNormalMode() {
    return std::make_shared<NormalMode>();
}

std::shared_ptr<IMode> createVimInsertMode() {
    return std::make_shared<InsertMode>();
}

std::shared_ptr<IMode> createVimVisualMode(bool linewise) {
    return std::make_shared<VisualMode>(linewise);
}

void typeInInsert(Editor &editor, const KeyEvent &key) {
    auto cursor = editor.cursor();
    if (key.key == Key::Backspace) {
        editor.cursor(erase(cursor));
        return;
    }
    if (key.key == Key::Delete) {
        if (cursor.x() < cursor.buffer().lineAt(cursor.y()).size() ||
            cursor.y() + 1 < cursor.buffer().lines().size()) {
            editor.cursor(erase(right(cursor)));
        }
        return;
    }
    if (key.key == Key::Tab) {
        insertTab(editor);
        return;
    }
    if (key.key != Key::Text) {
        return;
    }
    if (key.symbol == '\n') {
        // The blanks after the cursor go; the new line gets the indentation.
        auto &buffer = cursor.buffer();
        const auto line = FString{buffer.lineAt(cursor.y())};
        auto end = cursor.x();
        while (end < line.size() &&
               (line.at(end).c == ' ' || line.at(end).c == '\t')) {
            ++end;
        }
        if (end > cursor.x()) {
            erase(CursorRange{cursor, Cursor{buffer, end, cursor.y()}});
        }
        editor.cursor(copyIndentation(split(Cursor{buffer, cursor.pos()})));
        return;
    }
    editor.cursor(insert(key.symbol, cursor));
}

void finishInsert(Editor &editor) {
    auto &state = editor.vimState();
    // 2iX<esc>: the text once more for each count after the first.
    if (state.insertCount > 1) {
        const auto keys = state.insertKeys;
        for (int i = 1; i < state.insertCount; ++i) {
            for (auto &key : keys) {
                typeInInsert(editor, key);
            }
        }
    }
    state.insertCount = 0;
    state.insertKeys.clear();
    state.isRecording = false;
    editor.cursor(left(editor.cursor(), false));
    editor.mode(createVimNormalMode());
    state.wantedColumn = editor.cursor().x();
    state.wantsEnd = false;
    state.wantedAt = editor.cursor().pos();
}

} // namespace vim
