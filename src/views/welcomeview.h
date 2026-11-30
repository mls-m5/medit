#pragma once

#include "views/view.h"
#include <cstddef>

/// The start screen: drawn over the first editor when medit starts without
/// a file, until anything changes (see MainWindow::showWelcome). "medit",
/// the mode, a button to switch it, and the shortcuts to know first.
class WelcomeView : public View {
public:
    explicit WelcomeView(IView *parent)
        : View{parent} {}

    void draw(IScreen &screen) override;
    void onResize(size_t, size_t) override {}

    /// Whether `x`, `y` (window cells) is on the button, as last drawn.
    bool isButton(int x, int y) const;

private:
    size_t _buttonX = 0;
    size_t _buttonY = 0;
    size_t _buttonWidth = 0;
};
