#pragma once

#include "keys/event.h"
#include "modes/vim/vimparser.h"
#include "text/position.h"
#include "text/search.h"
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vim {

/// What vim keeps for one editor across commands and mode switches.
struct State {
    Parser parser;

    /// The column j and k try to keep (vim's curswant), and where the cursor
    /// was when it was set: moved some other way, it is the cursor's column.
    size_t wantedColumn = 0;
    Position wantedAt;
    bool wantsEnd = false; ///< After $: the end of every line

    /// The last f, F, t or T, for ; and ,.
    std::string lastFind;
    char32_t lastFindChar = 0;

    /// The last change, for `.`, and the keys typed in the insert it
    /// started (cw...<esc>).
    Parsed lastChange;
    std::vector<KeyEvent> lastInsert;
    /// The insert of the last change is still being typed.
    bool isRecording = false;

    /// An insert started with a count (2iX<esc>): the keys typed in it, to
    /// type count - 1 more times when it ends.
    int insertCount = 0;
    std::vector<KeyEvent> insertKeys;

    /// The cursor before each change, for where u puts it.
    std::vector<Position> undoCursors;

    /// Marks (m, ', `).
    std::map<char32_t, Position> marks;

    /// The last search (n, N, *, #).
    std::string lastSearch;
    bool lastSearchForward = true;
    bool lastSearchWholeWord = false;
    SearchOptions lastSearchOptions{
        .matchCase = true, .wholeWord = false, .regex = false};

    /// Repeating with `.`: nothing is recorded meanwhile.
    bool isRepeating = false;
};

} // namespace vim
