#pragma once

#if __has_include("sdlpp/surface.hpp")
// clang-format off
#include "screen/sdlppcompat.h" // Before sdlpp's headers
// clang-format on
#include "sdlpp/surface.hpp"
#define HAS_READ_PIXELS
#endif

class IPixelSource {
public:
    using PixelReturnType =
#ifdef HAS_READ_PIXELS
        sdl::Surface;
#else
        void;
#endif

    virtual ~IPixelSource() = default;

    virtual PixelReturnType readPixels() = 0;
};
