#include "text/displaycolumns.h"
#include <algorithm>
#include <iterator>

namespace {

struct Range {
    uint32_t first;
    uint32_t last;
};

// Combining marks and zero-width characters (the common blocks).
constexpr Range zeroWidth[] = {
    {0x0300, 0x036F}, // Combining diacritical marks
    {0x0483, 0x0489},
    {0x0591, 0x05BD},
    {0x0610, 0x061A},
    {0x064B, 0x065F},
    {0x0E31, 0x0E31},
    {0x0E34, 0x0E3A},
    {0x1AB0, 0x1AFF},
    {0x1DC0, 0x1DFF},
    {0x200B, 0x200F}, // Zero-width space, joiners, direction marks
    {0x20D0, 0x20FF},
    {0xFE00, 0xFE0F}, // Variation selectors
    {0xFE20, 0xFE2F},
};

// East Asian Wide and Fullwidth characters and emoji shown as wide, as
// terminals (wcwidth) do. Sorted, for the binary search.
constexpr Range wide[] = {
    {0x1100, 0x115F},   {0x231A, 0x231B},   {0x2329, 0x232A},
    {0x23E9, 0x23EC},   {0x23F0, 0x23F0},   {0x23F3, 0x23F3},
    {0x25FD, 0x25FE},   {0x2614, 0x2615},   {0x2648, 0x2653},
    {0x267F, 0x267F},   {0x2693, 0x2693},   {0x26A1, 0x26A1},
    {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},
    {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},
    {0x26F2, 0x26F3},   {0x26F5, 0x26F5},   {0x26FA, 0x26FA},
    {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},
    {0x2728, 0x2728},   {0x274C, 0x274C},   {0x274E, 0x274E},
    {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},
    {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},
    {0x2B50, 0x2B50},   {0x2B55, 0x2B55},   {0x2E80, 0x303E},
    {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},
    {0xA000, 0xA4CF},   {0xA960, 0xA97F},   {0xAC00, 0xD7A3},
    {0xF900, 0xFAFF},   {0xFE10, 0xFE19},   {0xFE30, 0xFE6F},
    {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},   {0x1F004, 0x1F004},
    {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A},
    {0x1F200, 0x1F251}, {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF},
    {0x1F900, 0x1F9FF}, {0x1FA70, 0x1FAFF}, {0x20000, 0x2FFFD},
    {0x30000, 0x3FFFD},
};

template <size_t N>
bool contains(const Range (&ranges)[N], uint32_t value) {
    auto it = std::upper_bound(std::begin(ranges),
                               std::end(ranges),
                               value,
                               [](uint32_t v, Range r) { return v < r.first; });
    return it != std::begin(ranges) && value <= std::prev(it)->last;
}

} // namespace

uint32_t codePoint(Utf8Char c) {
    const auto *data = reinterpret_cast<const unsigned char *>(c.data());
    // The length from the first byte: faster than counting the bytes.
    switch (utf8size(c.front())) {
    case 1:
        return data[0];
    case 2:
        return ((data[0] & 0x1Fu) << 6) | (data[1] & 0x3Fu);
    case 3:
        return ((data[0] & 0x0Fu) << 12) | ((data[1] & 0x3Fu) << 6) |
               (data[2] & 0x3Fu);
    case 4:
        return ((data[0] & 0x07u) << 18) | ((data[1] & 0x3Fu) << 12) |
               ((data[2] & 0x3Fu) << 6) | (data[3] & 0x3Fu);
    }
    return 0xFFFD;
}

size_t charColumns(Utf8Char c) {
    if (!(c.front() & 0x80)) {
        return 1; // ASCII, the common case, without looking it up.
    }
    const auto value = codePoint(c);
    // The common blocks without a lookup: Latin up to the combining marks,
    // kana and CJK ideographs, and Hangul syllables.
    if (value < 0x0300) {
        return 1;
    }
    if ((value >= 0x3041 && value <= 0x9FFF) ||
        (value >= 0xAC00 && value <= 0xD7A3)) {
        return 2;
    }
    if (contains(zeroWidth, value)) {
        return 0;
    }
    return contains(wide, value) ? 2 : 1;
}

size_t advance(Utf8Char c, size_t column, size_t tabWidth) {
    if (c == '\t') {
        tabWidth = std::max<size_t>(tabWidth, 1);
        return tabWidth - column % tabWidth;
    }
    return charColumns(c);
}

size_t columnOf(FStringView text, size_t index, size_t tabWidth) {
    auto column = size_t{0};
    const auto end = std::min(index, text.size());
    for (size_t i = 0; i < end; ++i) {
        column += advance(text.at(i).c, column, tabWidth);
    }
    return column + (index - end);
}

size_t indexAtColumn(FStringView text, size_t column, size_t tabWidth) {
    auto start = size_t{0};
    for (size_t i = 0; i < text.size(); ++i) {
        const auto next = start + advance(text.at(i).c, start, tabWidth);
        if (column < next) {
            return i;
        }
        start = next;
    }
    return text.size() + (column - start);
}

size_t textColumns(FStringView text, size_t tabWidth) {
    return columnOf(text, text.size(), tabWidth);
}

FString visibleColumns(FStringView text,
                       size_t from,
                       size_t width,
                       size_t tabWidth) {
    auto ret = FString{};
    const auto to = from + width;
    auto column = size_t{0};
    for (size_t i = 0; i < text.size() && column < to; ++i) {
        const auto &c = text.at(i);
        const auto columns = advance(c.c, column, tabWidth);
        const auto end = column + columns;
        if (end <= from && columns) {
            column = end;
            continue;
        }
        if (!columns) {
            // A combining mark goes with the character before it.
            if (column > from && !ret.empty()) {
                ret.emplace_back(c.c).f = c.f;
            }
            continue;
        }
        if (c.c == '\t' || column < from || end > to) {
            // A tab, or a wide character cut by an edge: its visible
            // columns as spaces.
            const auto first = std::max(column, from);
            const auto last = std::min(end, to);
            for (auto x = first; x < last; ++x) {
                ret.emplace_back(Utf8Char{' '}).f = c.f;
            }
        }
        else {
            ret.emplace_back(c.c).f = c.f;
        }
        column = end;
    }
    return ret;
}
