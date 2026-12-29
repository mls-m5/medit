#include "views/popup.h"
#include "screen/iscreen.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "views/frame.h"

Popup::Popup(IWindow *parent, FString title)
    : View{parent}
    , Window{parent}
    , _title{std::move(title)} {}

Popup::~Popup() = default;

void Popup::content(std::shared_ptr<IControl> content) {
    _content = std::move(content);
    placeContent();
}

void Popup::close() {
    if (isClosed()) {
        return;
    }
    Window::close();
    if (auto f = std::exchange(_onClose, nullptr)) {
        f();
    }
}

void Popup::onResize(size_t, size_t) {
    placeContent();
}

void Popup::placeContent() {
    if (!_content) {
        return;
    }
    _content->x(x() + 1);
    _content->y(y() + 1);
    _content->width(width() > 2 ? width() - 2 : 0);
    _content->height(height() > 2 ? height() - 2 : 0);
}

void Popup::draw(IScreen &screen) {
    if (width() < 2 || height() < 2) {
        return;
    }
    // The content's position follows the popup's, which can move without a
    // resize.
    placeContent();

    drawFrame(screen, x(), y(), width(), height(), _asciiFrame, _title);
    const auto blank = FString{width() - 2, FChar{' ', Palette::standard}};
    for (size_t row = 1; row + 1 < height(); ++row) {
        screen.draw(x() + 1, y() + row, blank);
    }

    if (_content && _content->width() > 0 && _content->height() > 0) {
        _content->draw(screen);
    }
}

bool Popup::keyPress(std::shared_ptr<IEnvironment> env) {
    if (isClosed()) {
        return false;
    }
    // Ctrl+W closes the popup, not the buffer behind it (or medit).
    if (env->key() == KeyEvent{Key::KeyCombination, 'W', Modifiers::Ctrl}) {
        close();
        return true;
    }
    if (_content && _content->keyPress(env)) {
        return true;
    }
    if (env->key() == KeyEvent{Key::Escape}) {
        close();
    }
    return true; // Nothing behind the popup gets the keys.
}

void Popup::updateCursor(IScreen &screen) const {
    if (_content) {
        _content->updateCursor(screen);
    }
    else {
        screen.cursor(x() + 1, y() + 1);
    }
}

bool Popup::mouseDown(int mouseX, int mouseY) {
    if (_content && _content->isInside(mouseX, mouseY)) {
        _content->mouseDown(mouseX, mouseY);
    }
    return true; // A click on the popup never reaches what is behind it.
}
