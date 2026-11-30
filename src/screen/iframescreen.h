#pragma once

/// A screen without a thread of its own: the browser's main loop calls
/// step() once a frame to read input and draw what has changed.
class IFrameScreen {
public:
    IFrameScreen() = default;
    IFrameScreen(const IFrameScreen &) = delete;
    IFrameScreen &operator=(const IFrameScreen &) = delete;
    virtual ~IFrameScreen() = default;

    /// Input and drawing once, without waiting.
    virtual void step() = 0;
};
