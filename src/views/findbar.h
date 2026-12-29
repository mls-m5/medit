#pragma once

#include "text/fstring.h"
#include "text/search.h"
#include "views/icontrol.h"
#include "views/view.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

class Editor;

/// The find bar (Ctrl+F): a search line with the toggles for case, whole
/// word and regex, and how many matches there are. It only edits the query;
/// the window searches (see onChange, onStep).
///
/// Enter and Down: the next match; Up: the one before; Alt+C, Alt+W and
/// Alt+R toggle the options. Escape is left to the popup, which closes.
class FindBar : public View, public IControl {
public:
    explicit FindBar(std::string query = {}, SearchOptions options = {});

    /// A second row (the file filter of find in project, the replacement)
    /// named `label`; Tab and Shift+Tab move between the rows, as a click
    /// in one does.
    void secondField(std::string label, std::string text);
    /// The second row's text, empty without the row.
    std::string second() const;

    /// Earlier queries, the oldest first: Alt+Up and Alt+Down go through
    /// them.
    void history(std::vector<std::string> queries) {
        _history = std::move(queries);
        _historyIndex = _history.size();
    }

    /// Without the toggles (only text, e.g. a replacement).
    void showToggles(bool value) {
        _showToggles = value;
    }

    /// Replacing: Enter on the second row replaces the current match (with
    /// false), Alt+A every match (with true).
    void onReplace(std::function<void(bool all)> f) {
        _replace = std::move(f);
    }
    ~FindBar() override;

    std::string query() const;
    const SearchOptions &options() const {
        return _options;
    }

    /// Shown after the toggles: "3/17", or an error in red.
    void status(FString text) {
        _status = std::move(text);
    }

    /// The query or an option changed.
    void onChange(std::function<void()> f) {
        _change = std::move(f);
    }
    /// Enter instead of going to the next match (vim's /: Enter accepts).
    void onEnter(std::function<void()> f) {
        _enter = std::move(f);
    }
    /// Enter, Down (1) or Up (-1).
    void onStep(std::function<void(int)> f) {
        _step = std::move(f);
    }

    //! @see IView
    void draw(IScreen &) override;
    void onResize(size_t, size_t) override;

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;
    bool mouseDown(int, int) override;

    //! @see IControl: what is typed goes to the search line.
    Editor *currentEditor() override;

private:
    /// The columns of the toggles and the status at the right.
    size_t rightColumns() const;
    void place();

    std::shared_ptr<Editor> _field;
    std::shared_ptr<Editor> _filesField; ///< The second row, or null
    std::string _secondLabel;
    std::vector<std::string> _history;
    size_t _historyIndex = 0; ///< _history.size(): what is typed now
    std::string _typed;       ///< What was typed before going back
    bool _showToggles = true;
    std::function<void(bool)> _replace;
    bool _onFiles = false; ///< Typing goes to the filter
    Editor &active() {
        return _onFiles && _filesField ? *_filesField : *_field;
    }
    SearchOptions _options;
    FString _status;
    std::function<void()> _change;
    std::function<void(int)> _step;
    std::function<void()> _enter;
};
