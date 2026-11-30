#pragma once

#include "sdlpp/render.hpp"
#include "sdlpp/surface.hpp"
#include "sdlpp/texture.hpp"
#include "sdlpp/ttf.hpp"
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>

namespace matscreen {

/// Where a character is drawn in the cache's atlas; empty for nothing to draw
/// (a space).
struct Glyph {
    SDL_Rect source = {0, 0, 0, 0};

    explicit operator bool() const {
        return source.w > 0 && source.h > 0;
    }
};

/// The characters drawn so far, all in one texture (an atlas), so that a whole
/// screen can be drawn with that one texture in one call instead of one per
/// character. The atlas grows when it is full; places already given out stay.
struct CharacterCache {
    ttf::Font font;
    std::string filename;
    int fontSize = 0;
    int charWidth = 0;
    int charHeight = 0;

    CharacterCache(const std::string &filename, int fontSize)
        : font{}
        , filename{filename}
        , fontSize{fontSize} {
        font = loadFont(filename, fontSize);
        refreshFontSize();
    }

    void resize(int fontSize) {
        font = loadFont(filename, fontSize);
        if (!_fallbackFilename.empty()) {
            _fallback = ttf::Font{_fallbackFilename.c_str(), fontSize};
        }
        refreshFontSize();
    }

    /// A font for the characters the main font lacks (e.g. DejaVu Sans Mono
    /// for box drawing, arrows, Greek); drawn in the main font's cells.
    void fallbackFont(const std::string &filename) {
        _fallbackFilename = filename;
        _fallback = ttf::Font{filename.c_str(), fontSize};
        clearAtlas(); // Characters drawn as missing before may be there now.
    }

    /// The glyph for the character `c` (UTF-8), drawn into the atlas the first
    /// time it is asked for.
    Glyph getCharacter(sdl::RendererView renderer, std::string_view c) {
        c = c.substr(0, 4);
        if (c.empty() || c == " ") {
            return {};
        }
        const auto key = toKey(c);
        if (auto found = _glyphs.find(key); found != _glyphs.end()) {
            return found->second;
        }
        return _glyphs[key] = add(renderer, std::string{c});
    }

    /// The atlas, for drawing the glyphs; null before the first one.
    SDL_Texture *texture() const {
        return _texture.get();
    }

    int atlasWidth() const {
        return _atlas ? _atlas->w : 0;
    }

    int atlasHeight() const {
        return _atlas ? _atlas->h : 0;
    }

private:
    ttf::Font loadFont(const std::string &filename, int size) {
        clearAtlas();
        this->filename = filename;
        this->fontSize = size;
        ttf::init();
        return ttf::Font{filename.c_str(), size};
    }

    void refreshFontSize() {
        if (!font) {
            std::cerr << "could not load font " << filename << "\n";
            std::exit(1);
        }
        auto a = font.renderGlyphBlended('a', {});
        charWidth = a->w;
        charHeight = a->h;
    }

    /// The code point of one UTF-8 character.
    static uint32_t decode(std::string_view c) {
        const auto b = [&](size_t i) {
            return static_cast<uint32_t>(static_cast<unsigned char>(c[i]));
        };
        if (c.empty()) {
            return 0;
        }
        if (b(0) < 0x80 || c.size() < 2) {
            return b(0);
        }
        if (b(0) < 0xE0) {
            return ((b(0) & 0x1F) << 6) | (b(1) & 0x3F);
        }
        if (b(0) < 0xF0 || c.size() < 4) {
            return c.size() < 3 ? 0
                                : ((b(0) & 0x0F) << 12) | ((b(1) & 0x3F) << 6) |
                                      (b(2) & 0x3F);
        }
        return ((b(0) & 0x07) << 18) | ((b(1) & 0x3F) << 12) |
               ((b(2) & 0x3F) << 6) | (b(3) & 0x3F);
    }

    static uint32_t toKey(std::string_view c) {
        auto ret = uint32_t{0};
        for (size_t i = 0; i < c.size(); ++i) {
            ret |= static_cast<uint32_t>(static_cast<unsigned char>(c[i]))
                   << (8 * i);
        }
        return ret;
    }

    void clearAtlas() {
        _glyphs.clear();
        _texture.reset();
        _atlas.reset();
        _shelfX = _shelfY = _shelfHeight = 0;
    }

    /// Draws `c` into the atlas, row by row ("shelves").
    Glyph add(sdl::RendererView renderer, const std::string &c) {
        // From the fallback font when only it has the character.
        auto *from = &font;
        if (_fallback) {
            const auto codePoint = decode(c);
            if (!TTF_GlyphIsProvided32(font.get(), codePoint) &&
                TTF_GlyphIsProvided32(_fallback.get(), codePoint)) {
                from = &_fallback;
            }
        }
        auto drawn = from->renderUTF8Blended(c.c_str(), {255, 255, 255, 255});
        if (!drawn) {
            return {};
        }
        auto surface = sdl::Surface{
            SDL_ConvertSurfaceFormat(drawn.get(), SDL_PIXELFORMAT_RGBA32, 0)};
        if (!surface) {
            return {};
        }
        const auto w = surface->w;
        const auto h = surface->h;
        if (!_atlas) {
            grow(renderer, 512);
        }
        if (_shelfX + w > _atlas->w) {
            _shelfX = 0;
            _shelfY += _shelfHeight + padding;
            _shelfHeight = 0;
        }
        while (_shelfY + h > _atlas->h || w > _atlas->w) {
            grow(renderer, _atlas->w * 2);
        }
        auto place = SDL_Rect{_shelfX, _shelfY, w, h};
        SDL_SetSurfaceBlendMode(surface.get(), SDL_BLENDMODE_NONE);
        SDL_BlitSurface(surface.get(), nullptr, _atlas.get(), &place);
        SDL_UpdateTexture(
            _texture.get(), &place, surface->pixels, surface->pitch);
        _shelfX += w + padding;
        _shelfHeight = std::max(_shelfHeight, h);
        return Glyph{place};
    }

    /// A larger atlas with the glyphs already in it at the same places.
    void grow(sdl::RendererView renderer, int size) {
        auto atlas = sdl::Surface{SDL_CreateRGBSurfaceWithFormat(
            0, size, size, 32, SDL_PIXELFORMAT_RGBA32)};
        SDL_FillRect(atlas.get(), nullptr, 0);
        if (_atlas) {
            SDL_SetSurfaceBlendMode(_atlas.get(), SDL_BLENDMODE_NONE);
            SDL_BlitSurface(_atlas.get(), nullptr, atlas.get(), nullptr);
        }
        _atlas = std::move(atlas);
        _texture = sdl::Texture{SDL_CreateTexture(renderer.get(),
                                                  SDL_PIXELFORMAT_RGBA32,
                                                  SDL_TEXTUREACCESS_STATIC,
                                                  size,
                                                  size)};
        SDL_SetTextureBlendMode(_texture.get(), SDL_BLENDMODE_BLEND);
        SDL_UpdateTexture(
            _texture.get(), nullptr, _atlas->pixels, _atlas->pitch);
    }

    /// Between glyphs, so that scaled drawing does not pick up a neighbour.
    static constexpr int padding = 1;

    std::unordered_map<uint32_t, Glyph> _glyphs;
    ttf::Font _fallback;
    std::string _fallbackFilename;
    sdl::Surface _atlas;
    sdl::Texture _texture;
    int _shelfX = 0;
    int _shelfY = 0;
    int _shelfHeight = 0;
};

} // namespace matscreen
