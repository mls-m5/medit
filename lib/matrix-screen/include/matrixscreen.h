#pragma once

#include "canvas.h"
#include "charactercache.h"
#include "sdlpp/pixels.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace matscreen {

/// A grid of character cells. All the backgrounds are drawn in one call and
/// all the glyphs in another (from the cache's atlas, coloured per vertex):
/// one draw call per cell is slow, especially with WebGL in a browser.
struct MatrixScreen {
    CharacterCache cache;
    Canvas canvas;

    MatrixScreen(int width,
                 int height,
                 std::string fontFilename,
                 int fontSize = 12)
        : cache{fontFilename, fontSize}
        , canvas{width, height} {}

    // Render the whole screen at once
    void render(sdl::RendererView renderer) {
        render(renderer, 0, 0, {0, 0, canvas.width, canvas.height});
    }

    sdl::Rect getDstRect(
        int x, int y, sdl::Rect rect, int targetX, int targetY) {

        return sdl::Rect{(x - rect.x) * cache.charWidth + targetX,
                         (y - rect.y) * cache.charHeight + targetY,
                         cache.charWidth,
                         cache.charHeight};
    }

    /// The cells in `rect`, its top left corner at `targetX`, `targetY`.
    void render(sdl::RendererView renderer,
                int targetX,
                int targetY,
                sdl::Rect rect) {
        _backgrounds.clear();
        _glyphs.clear();
        const auto right = std::min(rect.x + rect.w, canvas.width);
        const auto bottom = std::min(rect.y + rect.h, canvas.height);
        for (int y = std::max(rect.y, 0); y < bottom; ++y) {
            for (int x = std::max(rect.x, 0); x < right; ++x) {
                auto dst = getDstRect(x, y, rect, targetX, targetY);
                auto &cell = canvas.at(x, y);
                addQuad(_backgrounds, dst, cell.bg);
                if (cell.glyph) {
                    dst.w *= std::max(cell.columns, 1);
                    addQuad(_glyphs, dst, cell.fg, &cell.glyph);
                }
            }
        }
        draw(renderer, nullptr, _backgrounds);
        draw(renderer, cache.texture(), _glyphs);
    }

    /// Render a single cell highlighted
    void renderCursor(sdl::RendererView renderer,
                      sdl::Rect rect,
                      int cursorX,
                      int cursorY) {
        if (!canvas.isInside(cursorX, cursorY)) {
            return;
        }
        auto &cell = canvas.at(cursorX, cursorY);
        auto dst = getDstRect(cursorX, cursorY, rect, 0, 0);
        _backgrounds.clear();
        _glyphs.clear();
        addQuad(_backgrounds, dst, cell.fg);
        if (cell.glyph) {
            addQuad(_glyphs, dst, cell.bg, &cell.glyph);
        }
        draw(renderer, nullptr, _backgrounds);
        draw(renderer, cache.texture(), _glyphs);
    }

    void resize(int width, int height) {
        auto newCanvas = Canvas{width, height};

        for (int y = 0; y < std::min(canvas.height, newCanvas.height); ++y) {
            for (int x = 0; x < std::min(canvas.width, newCanvas.width); ++x) {
                newCanvas.at(x, y) = canvas.at(x, y);
            }
        }

        canvas = std::move(newCanvas);
    }

    void resizeFont(int fontSize) {
        cache.resize(fontSize);
        // The glyphs' places in the old atlas are gone.
        for (auto &cell : canvas.values) {
            cell.glyph = {};
        }
    }

    int fontSize() const {
        return cache.fontSize;
    }

    auto at(int x, int y) -> CanvasCell & {
        return canvas.at(x, y);
    }

private:
    /// Four corners (two triangles), with the atlas' coordinates for a glyph.
    void addQuad(std::vector<SDL_Vertex> &vertices,
                 sdl::Rect dst,
                 sdl::Color color,
                 const Glyph *glyph = nullptr) {
        const auto x0 = static_cast<float>(dst.x);
        const auto y0 = static_cast<float>(dst.y);
        const auto x1 = static_cast<float>(dst.x + dst.w);
        const auto y1 = static_cast<float>(dst.y + dst.h);
        auto u0 = 0.f, v0 = 0.f, u1 = 0.f, v1 = 0.f;
        if (glyph) {
            const auto w = static_cast<float>(cache.atlasWidth());
            const auto h = static_cast<float>(cache.atlasHeight());
            const auto &s = glyph->source;
            u0 = static_cast<float>(s.x) / w;
            v0 = static_cast<float>(s.y) / h;
            u1 = static_cast<float>(s.x + s.w) / w;
            v1 = static_cast<float>(s.y + s.h) / h;
        }
        const auto c = SDL_Color{color.r, color.g, color.b, color.a};
        vertices.push_back({{x0, y0}, c, {u0, v0}});
        vertices.push_back({{x1, y0}, c, {u1, v0}});
        vertices.push_back({{x1, y1}, c, {u1, v1}});
        vertices.push_back({{x0, y1}, c, {u0, v1}});
    }

    void draw(sdl::RendererView renderer,
              SDL_Texture *texture,
              const std::vector<SDL_Vertex> &vertices) {
        if (vertices.empty()) {
            return;
        }
        const auto quads = vertices.size() / 4;
        while (_indices.size() < quads * 6) {
            const auto i = static_cast<int>(_indices.size() / 6 * 4);
            _indices.insert(_indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
        }
        SDL_RenderGeometry(renderer.get(),
                           texture,
                           vertices.data(),
                           static_cast<int>(vertices.size()),
                           _indices.data(),
                           static_cast<int>(quads * 6));
    }

    std::vector<SDL_Vertex> _backgrounds;
    std::vector<SDL_Vertex> _glyphs;
    std::vector<int> _indices;
};

} // namespace matscreen
