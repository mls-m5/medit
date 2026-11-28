#pragma once

#include "views/controls/control.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

/// On or off: "[x] on". Space, Enter, the arrows and h/l toggle it.
class CheckBox : public Control {
public:
    explicit CheckBox(bool value = false)
        : _value{value} {}

    bool value() const {
        return _value;
    }
    void value(bool value) {
        _value = value;
    }

    void draw(IScreen &) override;
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    bool mouseDown(int, int) override;

private:
    bool _value;
};

/// One of a few options: "< column >" when selected. Left and h pick the
/// one before, Right, l, Space and Enter the one after.
class Choice : public Control {
public:
    explicit Choice(std::vector<std::string> options, size_t index = 0);

    const std::string &value() const;
    /// Selects `value` if it is one of the options. @return true if it was.
    bool value(const std::string &value);

    size_t index() const {
        return _index;
    }
    const std::vector<std::string> &options() const {
        return _options;
    }

    void draw(IScreen &) override;
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    bool mouseDown(int, int) override;

private:
    void step(int direction);

    std::vector<std::string> _options;
    size_t _index = 0;
};

/// A line of text. Enter edits it in an editor in insert mode; Enter again
/// keeps the text and Escape goes back to the value before.
class TextField : public Control {
public:
    /// @return An error message, or empty if `text` is accepted.
    using Validator = std::function<std::string(const std::string &text)>;

    explicit TextField(std::string value = {});
    ~TextField() override;

    const std::string &value() const {
        return _value;
    }
    void value(std::string value) {
        _value = std::move(value);
    }

    /// Shown, dimmed, when the value is empty.
    void placeholder(FString text) {
        _placeholder = std::move(text);
    }

    void validator(Validator f) {
        _validator = std::move(f);
    }

    bool editing() const override {
        return _editor != nullptr;
    }
    Editor *currentEditor() override {
        return _editor.get();
    }
    FString message() const override {
        return FString{_error};
    }

    void draw(IScreen &) override;
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;

protected:
    /// The keys before editing starts; NumberField steps with the arrows.
    virtual bool keyPressNotEditing(std::shared_ptr<IEnvironment> env);

    /// Sets the value as the user did.
    void change(std::string value);

private:
    void startEditing();
    void placeEditor();

    std::string _value;
    FString _placeholder;
    Validator _validator;
    std::string _error;
    std::unique_ptr<Editor> _editor;
};

/// A question to answer with y or n, for example before deleting something:
/// the message's lines, and the keys below them. Escape is left to the popup
/// it is in, which can take it as no.
class Confirmation : public View, public IControl {
public:
    /// `yes` names what y does, e.g. "remove".
    Confirmation(FString message, std::string yes);

    /// Called once, with true for y and false for n.
    void onAnswer(std::function<void(bool)> f) {
        _answer = std::move(f);
    }

    void draw(IScreen &) override;
    void onResize(size_t, size_t) override {}
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;
    bool mouseDown(int, int) override {
        return true;
    }

    /// The rows it needs.
    size_t rows() const {
        return _lines.size() + 2;
    }

private:
    void answer(bool yes);

    std::vector<FString> _lines;
    std::string _yes;
    std::function<void(bool)> _answer;
};

/// A whole number from `min` to `max`. Left and h decrease it, Right and l
/// increase it, and Enter edits it as text.
class NumberField : public TextField {
public:
    NumberField(size_t value, size_t min = 0, size_t max = 1'000'000);

    size_t number() const;
    void number(size_t value);

protected:
    bool keyPressNotEditing(std::shared_ptr<IEnvironment> env) override;

private:
    size_t _min;
    size_t _max;
};
