// Copyright Mattias Larsson Sköld

#include "normalmode.h"
#include "modes/humanmode.h"
#include "modes/vim/vimmodes.h"
#include <memory>

std::shared_ptr<IMode> createNormalMode(bool human) {
    // Vim's normal mode is on the parser and the engine (docs/vim-review.md).
    if (human) {
        return createHumanMode();
    }
    return vim::createVimNormalMode();
}
