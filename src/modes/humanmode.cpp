#include "modes/humanmode.h"
#include "keys/event.h"
#include "modes/insertmode.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorrangeops.h"
#include "views/editor.h"

namespace {

class HumanMode : public IMode {
public:
    bool keyPress(std::shared_ptr<IEnvironment> env) override {
        const auto key = env->key();
        auto &editor = env->editor();
        if (key.key == Key::Escape) {
            editor.clearSelection();
            return true;
        }
        // Undo and redo a word at a time (insert mode's go by the edit).
        if (key.key == Key::KeyCombination &&
            key.modifiers == Modifiers::Ctrl &&
            (key.symbol == 'Z' || key.symbol == 'Y')) {
            editor.buffer().history().markMajor();
            const auto result = key.symbol == 'Z'
                                    ? editor.buffer().history().undoMajor()
                                    : editor.buffer().history().redoMajor();
            if (result == UndoResult::Conflict) {
                env->statusMessage(
                    FString{"can't undo: someone changed this text since",
                            Palette::error});
            }
            _wasWordCharacter = false;
            return true;
        }
        // An undo step ends where a word does: before a blank, a new line
        // or any key that is not text (a move, a shortcut).
        const auto isWordCharacter =
            key.key == Key::Text && key.modifiers == Modifiers::None &&
            key.symbol != ' ' && key.symbol != '\n' && key.symbol != '\t';
        if (!isWordCharacter || !_wasWordCharacter) {
            editor.buffer().history().markMajor();
        }
        _wasWordCharacter = isWordCharacter;
        // A selection is replaced by what is typed, and removed by
        // Backspace and Delete, as in other editors.
        if (auto selection = editor.selection(); !selection.empty()) {
            const auto isTyping =
                key.key == Key::Text && key.modifiers == Modifiers::None;
            const auto isErase =
                key.key == Key::Backspace || key.key == Key::Delete;
            if (isTyping || isErase) {
                editor.buffer().history().markMajor();
                editor.cursor(erase(selection));
                editor.clearSelection();
                if (isErase) {
                    return true;
                }
            }
        }
        return _inner->keyPress(env);
    }

    std::string_view name() const override {
        return "human";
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
        return true; // The cursor may be after a line's last character.
    }
    bool isSelectionInclusive() const override {
        return false; // The cursor is between characters.
    }
    bool isEverythingMajor() const override {
        return false; // Words, see keyPress.
    }

private:
    std::shared_ptr<IMode> _inner = createInsertMode();
    bool _wasWordCharacter = false;
};

} // namespace

std::shared_ptr<IMode> createHumanMode() {
    return std::make_shared<HumanMode>();
}
