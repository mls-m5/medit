#pragma once

#include "views/view.h"
#include <cstddef>
#include <functional>
#include <string>

/// The start screen: drawn over the first editor when medit starts without
/// a file, until anything changes (see MainWindow::showWelcome). "medit",
/// the mode, a button to switch it, and the shortcuts to know first.
class WelcomeView : public View {
public:
    /// `isHuman`: the window's keymap, for the mode and the button
    WelcomeView(IView *parent, std::function<bool()> isHuman)
        : View{parent}
        , _isHuman{std::move(isHuman)} {}

    void draw(IScreen &screen) override;
    void onResize(size_t, size_t) override {}

    /// A line of its own under the art ("the lounge: ..."); empty for none
    void note(std::string text) {
        _note = std::move(text);
    }

    /// Whether `x`, `y` (window cells) is on the button, as last drawn.
    bool isButton(int x, int y) const;

private:
    std::function<bool()> _isHuman;
    std::string _note;
    size_t _buttonX = 0;
    size_t _buttonY = 0;
    size_t _buttonWidth = 0;
};
