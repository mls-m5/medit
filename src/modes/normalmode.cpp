// Copyright Mattias Larsson Sköld

#include "normalmode.h"
#include "modes/humanmode.h"
#include "modes/vim/vimmodes.h"
#include <memory>

std::shared_ptr<IMode> createNormalMode() {
    // The mode editors are in: human mode with "keymap": "human", else vim's
    // normal mode on the parser and the engine (docs/vim-review.md).
    if (isHumanKeymap()) {
        return createHumanMode();
    }
    return vim::createVimNormalMode();
}
