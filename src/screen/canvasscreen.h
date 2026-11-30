#pragma once

#ifdef __EMSCRIPTEN__

#include "screen/iscreen.h"
#include <emscripten/val.h>
#include <memory>

/// A screen in a browser drawn with the canvas' own text drawing (the
/// browser's fonts and antialiasing, any character the system has), with
/// typed text through a hidden text field (IME, phone keyboards). It is also
/// an IFrameScreen: the page's main loop calls step() once a frame.
/// Chosen with --canvas (?renderer=canvas on the page).
std::unique_ptr<IScreen> createCanvasScreen();
/// On this canvas: several screens can share a page, each with its own
/// canvas, text field, paste and IME (docs/embed-design.md).
std::unique_ptr<IScreen> createCanvasScreen(emscripten::val canvas);

#endif
