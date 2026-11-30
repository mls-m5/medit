#include "modes/humanmode.h"
#include "keys/event.h"
#include "modes/insertmode.h"
#include "script/ienvironment.h"
#include "text/buffer.h"
#include "views/editor.h"

namespace {

bool humanKeymapValue = false;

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
            if (key.symbol == 'Z') {
                editor.buffer().history().undoMajor();
            }
            else {
                editor.buffer().history().redoMajor();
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
        return true;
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

bool isHumanKeymap() {
    return humanKeymapValue;
}

void humanKeymap(bool value) {
    humanKeymapValue = value;
}
