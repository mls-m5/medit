#pragma once

#include "text/fstring.h"
#include "views/icontrol.h"
#include "views/view.h"
#include <functional>
#include <memory>
#include <vector>

class Buffer;
class KeyEvent;

/// The recent buffers (Ctrl+Tab), most recent first, with the chosen one
/// marked. Ctrl+Tab and Ctrl+PageDown choose the next one, Ctrl+Shift+Tab
/// and Ctrl+PageUp the one before, as do Down and Up; Enter takes the
/// chosen one now. The window takes it a moment after the last key (see
/// onActivity), since a terminal cannot tell when Ctrl is let go.
class BufferSwitcher : public View, public IControl {
public:
    /// `names[i]` is shown for `buffers[i]`.
    BufferSwitcher(std::vector<std::shared_ptr<Buffer>> buffers,
                   std::vector<FString> names);

    /// Moves the choice by `step` (1 the next, -1 the one before), around
    /// the ends.
    void move(int step);

    size_t current() const {
        return _current;
    }
    std::shared_ptr<Buffer> chosen() const;

    /// Called with the chosen buffer on Enter.
    void onChoose(std::function<void(std::shared_ptr<Buffer>)> f) {
        _choose = std::move(f);
    }
    /// Called after each key that moves the choice.
    void onActivity(std::function<void()> f) {
        _activity = std::move(f);
    }

    /// The rows it needs.
    size_t rows() const {
        return _names.size();
    }

    /// Whether `key` moves to the next (1) or the previous (-1) buffer, or
    /// neither (0).
    static int step(const KeyEvent &key);

    //! @see IView
    void draw(IScreen &) override;

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;
    bool mouseDown(int, int) override {
        return true;
    }

private:
    std::vector<std::shared_ptr<Buffer>> _buffers;
    std::vector<FString> _names;
    size_t _current = 0;
    std::function<void(std::shared_ptr<Buffer>)> _choose;
    std::function<void()> _activity;
};
