// Copyright Mattias Larsson Sköld

#include "visualmode.h"
#include "modes/vim/vimmodes.h"

std::shared_ptr<IMode> createVisualMode(bool isBlockSelection) {
    // Vim's visual mode on the parser and the engine (docs/vim-review.md).
    return vim::createVimVisualMode(isBlockSelection);
}
