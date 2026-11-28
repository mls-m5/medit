#pragma once

#include "keys/event.h"
#include "text/fstring.h"
#include "views/icontrol.h"
#include "views/view.h"
#include <functional>

/// A value in a form (see Form): drawn on one row and given the keys while
/// its row is selected. A control handles only its own keys, so that the
/// form can move between rows with the rest.
class Control : public View, public IControl {
public:
    Control()
        : View{nullptr} {}

    bool focused() const {
        return _focused;
    }
    void focused(bool value) {
        _focused = value;
    }

    /// Takes every key, for example a text field being edited.
    virtual bool editing() const {
        return false;
    }

    /// Shown below the form instead of the description, e.g. why a value
    /// was not accepted.
    virtual FString message() const {
        return {};
    }

    /// Called when the user changes the value.
    void onChange(std::function<void()> f) {
        _onChange = std::move(f);
    }

    //! @see IKeySink
    void updateCursor(IScreen &screen) const override;
    bool mouseDown(int, int) override {
        return false;
    }

protected:
    void changed() {
        if (_onChange) {
            _onChange();
        }
    }

    /// The format of the value: highlighted on the selected row.
    FormatType style() const;

private:
    bool _focused = false;
    std::function<void()> _onChange;
};

namespace controlkeys {

inline bool isEnter(const KeyEvent &key) {
    return key.key == Key::Text && (key.symbol == '\n' || key.symbol == '\r');
}

inline bool isSpace(const KeyEvent &key) {
    return key.key == Key::Space || (key.key == Key::Text && key.symbol == ' ');
}

inline bool isText(const KeyEvent &key, char c) {
    return key.key == Key::Text && !key.hasModifiers() && key.symbol == c;
}

/// Left or h.
inline bool isLeft(const KeyEvent &key) {
    return key.key == Key::Left || isText(key, 'h');
}

/// Right or l.
inline bool isRight(const KeyEvent &key) {
    return key.key == Key::Right || isText(key, 'l');
}

} // namespace controlkeys
