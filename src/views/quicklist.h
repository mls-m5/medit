#pragma once
#include <optional>
#include <string>
#include <utility>

#include "text/fuzzymatch.h"
#include "views/editor.h"
#include "views/listview.h"
#include <filesystem>

/// One row of a quick list.
struct QuickListItem {
    FString text;             // Shown and matched; its formatting is kept
    std::string value;        // Passed to the callback when selected
    size_t emphasisStart = 0; // Matches from here score higher (file names)
    FString hint;             // Shown right-aligned and not matched
};

/// Where in a file "main.cpp:120" or "main.cpp:120:5" points (from 1).
struct LineSuffix {
    std::string text; ///< Before the numbers ("main.cpp")
    std::optional<size_t> line;
    std::optional<size_t> column;
};

/// "main.cpp:120:5": the name, the line and the column, as other editors
/// take them; the whole text as the name when there are no numbers.
LineSuffix splitLineSuffix(const std::string &text);

/// A search field with a list below it. The list is filtered with fuzzy
/// matching as the user types; the best matches come first.
class QuickList : public Editor {
public:
    using PopulateRetT = std::vector<QuickListItem>;
    using PopulateFunctionT = std::function<PopulateRetT()>;

    /// At most this many rows are shown.
    static constexpr size_t maxShown = 200;

    QuickList(const QuickList &) = delete;
    QuickList(QuickList &&) = delete;
    QuickList &operator=(const QuickList &) = delete;
    QuickList &operator=(QuickList &&) = delete;
    QuickList(IView *parent, PopulateFunctionT);
    ~QuickList() override;

    // @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

    // @see IView
    void draw(IScreen &) override;

    void callback(std::function<void(std::filesystem::path)> f);

    void visible(bool value);

    bool visible() const;

    /// Reads the items again and filters them with the current text.
    void updateList();

    /// Filters the items read by the last updateList().
    void filter();

    /// The rows currently shown, best first, as their values.
    std::vector<std::string> shownValues() const;

    /// Whether ":120" (and ":120:5") after the text is a line (and column),
    /// left out when filtering (see lineNumber).
    void acceptsLineNumber(bool value) {
        _acceptsLineNumber = value;
    }
    /// The line and column typed after the text (acceptsLineNumber).
    LineSuffix lineNumber();

    /// The rows are at most this wide (0: as wide as the widest needs).
    void maxRowWidth(size_t width) {
        _maxRowWidth = width;
    }

    ListView &list() {
        return _list;
    }

private:
    ListView _list;
    PopulateFunctionT _populate;
    PopulateRetT _items;
    std::vector<FuzzyCandidate> _candidates;
    std::vector<std::string> _shownValues;
    size_t _maxRowWidth = 0;
    bool _acceptsLineNumber = false;
};
