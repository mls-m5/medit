#pragma once

#include "text/fstring.h"
#include "text/fstringview.h"
#include "text/utf8char.h"
#include <cstddef>
#include <cstdint>

// How text is laid out in screen columns. A character is not always one
// column: wide East Asian characters and most emoji take two, combining marks
// none, and a tab reaches the next tab stop. Views count in columns; the
// screens draw what the views give them (with tabs already expanded) and
// give a wide character two cells.

/// Columns between tab stops unless the settings say otherwise.
constexpr size_t defaultTabWidth = 4;

/// The Unicode code point of `c`, or 0xFFFD for invalid UTF-8.
uint32_t codePoint(Utf8Char c);

/// 0, 1 or 2 columns. A tab counts as 1 here; see advance().
size_t charColumns(Utf8Char c);

/// The columns `c` takes when it starts at `column`: tabs reach the next tab
/// stop.
size_t advance(Utf8Char c, size_t column, size_t tabWidth = defaultTabWidth);

/// The column where the character at `index` starts. Past the end, each
/// further index is one more column (where the cursor goes after the text).
size_t columnOf(FStringView text,
                size_t index,
                size_t tabWidth = defaultTabWidth);

/// The index of the character that covers `column`. Past the end of the text,
/// the index after the last character plus the extra columns.
size_t indexAtColumn(FStringView text,
                     size_t column,
                     size_t tabWidth = defaultTabWidth);

/// The columns of the whole text.
size_t textColumns(FStringView text, size_t tabWidth = defaultTabWidth);

/// The part of `text` seen from column `from`, at most `width` columns wide,
/// with tabs as spaces. A wide character cut by either edge becomes spaces,
/// so that what follows stays in its columns. Formats are kept.
FString visibleColumns(FStringView text,
                       size_t from,
                       size_t width,
                       size_t tabWidth = defaultTabWidth);
