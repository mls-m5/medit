#pragma once

#include "text/fstring.h"
#include "views/icontrol.h"
#include "views/window.h"
#include <functional>
#include <memory>

/// A window shown over the others, with a frame and a title. The main window
/// gives it an area (see MainWindow::showPopup), draws it last and gives it
/// every key until it closes. The content is one control inside the frame.
///
/// Keys go to the content first, but Ctrl+W, which closes the popup. Escape
/// closes it if the content does not use it; it closes as well when the
/// content calls close().
class Popup : public Window {
    IView *_anchor = nullptr;

public:
    Popup(IWindow *parent, FString title = {});
    ~Popup() override;

    void content(std::shared_ptr<IControl> content);
    IControl *content() const {
        return _content.get();
    }

    const FString &title() const {
        return _title;
    }
    void title(FString value) {
        _title = std::move(value);
    }

    /// The frame in + - | (the setting "signs": "ascii")
    void asciiFrame(bool value) {
        _asciiFrame = value;
    }

    /// At most this many columns and rows (0: no limit); centered in the
    /// area the window gives it when there is more room.
    void maxSize(size_t width, size_t height) {
        _maxWidth = width;
        _maxHeight = height;
    }
    size_t maxWidth() const {
        return _maxWidth;
    }
    size_t maxHeight() const {
        return _maxHeight;
    }

    /// Placed in the top right corner of `view` (the find bar over an
    /// editor) instead of centered; null for centered.
    void anchor(IView *view) {
        _anchor = view;
    }
    IView *anchor() const {
        return _anchor;
    }

    /// Called once when the popup closes.
    void onClose(std::function<void()> f) {
        _onClose = std::move(f);
    }

    //! @see IWindow
    void close() override;
    /// The content's editor, for example a text field being edited.
    Editor *currentEditor() override {
        return _content ? _content->currentEditor() : nullptr;
    }

    //! @see IView
    void draw(IScreen &) override;
    void onResize(size_t oldWidth, size_t oldHeight) override;

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;
    bool mouseDown(int x, int y) override;

private:
    void placeContent();

    FString _title;
    bool _asciiFrame = false;
    std::shared_ptr<IControl> _content;
    std::function<void()> _onClose;
    size_t _maxWidth = 0;
    size_t _maxHeight = 0;
};
