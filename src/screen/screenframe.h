#pragma once

#include "screen/cursorstyle.h"
#include "text/fstring.h"
#include <optional>
#include <string>
#include <vector>

class Archive;
class IScreen;

/// What a screen got between two refreshes, sent as one message (see
/// SerializeScreen): the drawn rows, the cursor, and the title and cursor
/// style when they were set.
///
/// A row is its text as UTF-8 (one character per cell, an empty cell as NUL)
/// and its formats as runs of [first cell, number of cells, format]:
///   {"x": 0, "y": 5, "text": "int a;", "styles": [[0, 3, 4], [3, 3, 1]]}
struct ScreenFrame {
    struct Row {
        size_t x = 0;
        size_t y = 0;
        std::string text;
        std::vector<std::vector<long long>> styles;

        Row() = default;
        Row(size_t x, size_t y, FStringView str);

        FString cells() const;

        void visit(Archive &arch);
    };

    bool clear = false;
    std::vector<Row> rows;
    size_t cursorX = 0;
    size_t cursorY = 0;
    std::optional<CursorStyle> cursorStyle;
    std::optional<std::string> title;

    /// Draws the frame on the screen and refreshes it
    void apply(IScreen &screen) const;

    void visit(Archive &arch);
};
