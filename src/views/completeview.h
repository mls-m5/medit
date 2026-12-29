#pragma once

#include "completion/autocomplete.h"
#include "completion/icompletionsource.h"
#include "core/plugins.h"
#include "meditfwd.h"
#include "text/cursor.h"
#include "views/listview.h"
#include "views/view.h"

class CompleteView : public View, IKeySink {
public:
    struct CompletionResult {
        std::string value;
        std::string postfix;
        /// Characters before the cursor to remove first: the word typed,
        /// when the chosen item does not start with it (the list matches
        /// anywhere in the names)
        size_t erase = 0;
    };

    CompleteView(IView *parent, Plugins::ListT<ICompletionSource>);

    //! @param cursorPosition is the cursors position _on the screen_
    void triggerShow(std::shared_ptr<IEnvironment>);

    void updateCompletion(std::string str);

    //! @see IView: the list in a frame, as a popup's
    void draw(IScreen &screen) override;

    /// The frame in + - | (the setting "signs": "ascii")
    void asciiFrame(bool value) {
        _asciiFrame = value;
    }

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

    //! @see IKeySink
    void updateCursor(IScreen &screen) const override {
        _list.updateCursor(screen);
    }

    void callback(std::function<void(CompletionResult)> f);

    void setCursor(Cursor cursor, const Editor &bufferView);

    bool mouseDown(int x, int ty) override {
        return false;
    }

private:
    void currentText(std::string str);

    /// The list's rows and place: below the word, or above it when there
    /// is more room there (near the bottom of the editor), with a row for
    /// the frame on each side
    void place();

    ListView _list;
    AutoComplete _autoComplete;
    std::string _currentText;
    /// Where the word is on the screen, and the editor's rows and columns
    /// around it
    size_t _wordX = 0;
    size_t _wordY = 0;
    size_t _top = 0;
    size_t _bottom = 0;
    size_t _left = 0;
    size_t _right = 0;
    bool _asciiFrame = false;
};
