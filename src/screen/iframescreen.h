#pragma once

#include <string>
#include <vector>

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

    /// The text of its rows as drawn, for a page's tests
    virtual std::vector<std::string> rows() const {
        return {};
    }
};
