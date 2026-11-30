#pragma once

#include "charactercache.h"
#include "sdlpp/render.hpp"
#include "sdlpp/texture.hpp"
#include <vector>

namespace matscreen {

struct CanvasCell {
    Glyph glyph = {}; ///< In the character cache's atlas

    sdl::Color fg = {255, 255, 255, 255};
    sdl::Color bg = {0, 0, 0, 255};

    /// Cells the glyph covers: 2 for a wide character (the next cell is not
    /// drawn over then, only its background).
    int columns = 1;
};

struct Canvas {
    int width = 0;
    int height = 0;
    std::vector<CanvasCell> values;

    Canvas(int width, int height)
        : width(width)
        , height(height) {
        values.resize(width * height);
    }

    auto at(int x, int y) -> CanvasCell & {
        return values.at(y * width + x);
    }

    bool isInside(int x, int y) {
        return x >= 0 && y >= 0 && x < width && y < height;
    }

    void clear() {
        for (auto &value : values) {
            value = {};
        }
    }
};

} // namespace matscreen
