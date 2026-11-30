#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/// Where in a file "main.cpp:120" or "main.cpp:120:5" points (from 1).
struct LineSuffix {
    std::string text; ///< Before the numbers ("main.cpp")
    std::optional<size_t> line;
    std::optional<size_t> column;
};

/// "main.cpp:120:5": the name, the line and the column, as other editors
/// take them; the whole text as the name when there are no numbers.
LineSuffix splitLineSuffix(const std::string &text);

/// The "path:line" or "path:line:column" that `line` has at `column` (a
/// compiler's "src/main.cpp:120:5: error: ..."), if there is one.
std::optional<LineSuffix> fileLocationAt(std::string_view line, size_t column);
