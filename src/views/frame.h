#pragma once

#include "text/fstring.h"
#include <cstddef>

class IScreen;

/// A frame around the area at `x`, `y`, `width` by `height` (the frame
/// included), as popups, the completion list and the note at the cursor
/// have: box drawing characters, or + - | with `ascii` (the setting
/// "signs": "ascii"). Only the border is drawn; a title, if any, goes in the
/// top line, cut to fit.
void drawFrame(IScreen &screen,
               size_t x,
               size_t y,
               size_t width,
               size_t height,
               bool ascii = false,
               const FString &title = {});
