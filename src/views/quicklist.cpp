#include "quicklist.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/displaycolumns.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace {

constexpr size_t hintGap = 4;
constexpr size_t minWidth = 40;

/// The text with the matched characters highlighted.
FString highlighted(FString text, const std::vector<size_t> &positions) {
    for (auto position : positions) {
        if (position < text.size()) {
            text.at(position).f = Palette::statement;
        }
    }
    return text;
}

bool isBlankPattern(const FString &pattern) {
    return std::all_of(pattern.begin(), pattern.end(), [](const FChar &c) {
        return c.c == ' ' || c.c == '_';
    });
}

} // namespace

QuickList::QuickList(IView *parent, PopulateFunctionT populateFunction)
    : Editor{parent, std::make_shared<Buffer>(true)}
    , _list{parent}
    , _populate{populateFunction} {
    _list.x(0);
    _list.y(1);
    _list.width(20);
    _list.height(20);
}

bool QuickList::keyPress(std::shared_ptr<IEnvironment> env) {
    if (_list.keyPress(env)) {
        return true;
    }
    else {
        auto ret = Editor::keyPress(env);

        filter();
        return ret;
    }
}

QuickList::~QuickList() = default;

LineSuffix QuickList::lineNumber() {
    if (!_acceptsLineNumber) {
        return {buffer().text(), std::nullopt, std::nullopt};
    }
    return splitLineSuffix(buffer().text());
}

namespace {

/// A ":<number>" at the end of text[0, end): where the colon is, and the
/// number.
std::optional<std::pair<size_t, size_t>> numberSuffix(const std::string &text,
                                                      size_t end) {
    auto digits = end;
    while (digits > 0 &&
           std::isdigit(static_cast<unsigned char>(text[digits - 1]))) {
        --digits;
    }
    if (digits == end || digits == 0 || text[digits - 1] != ':' ||
        end - digits > 9) {
        return std::nullopt;
    }
    return std::pair{
        digits - 1,
        static_cast<size_t>(std::stoul(text.substr(digits, end - digits)))};
}

std::optional<size_t> positive(size_t n) {
    return n ? std::optional{n} : std::nullopt;
}

} // namespace

LineSuffix splitLineSuffix(const std::string &text) {
    auto end = text.size();
    while (end > 0 && text[end - 1] == '\n') {
        --end; // The field's last newline.
    }
    auto last = numberSuffix(text, end);
    if (!last) {
        return {text, std::nullopt, std::nullopt};
    }
    // main.cpp:120:5 or main.cpp:120
    if (auto first = numberSuffix(text, last->first)) {
        return {text.substr(0, first->first),
                positive(first->second),
                positive(last->second)};
    }
    return {text.substr(0, last->first), positive(last->second), std::nullopt};
}


void QuickList::draw(IScreen &screen) {
    if (Editor::visible()) {
        Editor::draw(screen);
        _list.draw(screen);
    }
}

void QuickList::callback(std::function<void(std::filesystem::path)> f) {
    _list.callback([f, this](auto &&, size_t, auto &&path) {
        if (path.has_value()) {
            f(std::any_cast<std::string>(path));
        }
        else {
            f({});
        }
        buffer().clear();
    });
}

void QuickList::visible(bool value) {
    _list.visible(value);
    Editor::visible(value);

    if (value) {
        updateList();
    }
}

bool QuickList::visible() const {
    return _list.visible();
}

void QuickList::updateList() {
    // Read once per opening, not per key press: listing project files can be
    // slow, and the list rarely changes while the user types.
    _items = _populate();
    _candidates.clear();
    _candidates.reserve(_items.size());
    for (auto &item : _items) {
        _candidates.push_back({item.text, item.emphasisStart});
    }
    filter();
}

void QuickList::filter() {
    _list.clear();
    _shownValues.clear();

    const auto pattern =
        FString{_acceptsLineNumber ? splitLineSuffix(buffer().text()).text
                                   : buffer().text()};

    struct Row {
        const QuickListItem *item = nullptr;
        std::vector<size_t> positions;
    };
    auto rows = std::vector<Row>{};
    if (isBlankPattern(pattern)) {
        // Nothing typed: keep the order the list was given in.
        for (size_t i = 0; i < _items.size() && i < maxShown; ++i) {
            rows.push_back({&_items[i], {}});
        }
    }
    else {
        for (auto &ranked : fuzzyRank(pattern, _candidates, maxShown)) {
            rows.push_back(
                {&_items.at(ranked.index), std::move(ranked.match.positions)});
        }
    }

    auto textWidth = size_t{0};
    auto hintWidth = size_t{0};
    for (auto &row : rows) {
        textWidth = std::max(textWidth, textColumns(row.item->text));
        hintWidth = std::max(hintWidth, textColumns(row.item->hint));
    }
    // Every row as wide as the widest, with a margin, so the list is drawn as
    // a box over the editor instead of ragged lines; at most maxRowWidth.
    auto rowWidth = std::max(
        minWidth, textWidth + (hintWidth ? hintGap + hintWidth : 0) + 2);
    if (_maxRowWidth) {
        rowWidth = std::min(rowWidth, std::max<size_t>(_maxRowWidth, 4));
    }

    for (auto &row : rows) {
        auto hint = row.item->hint;
        auto hintColumns = textColumns(hint);
        if (hintColumns && hintColumns + hintGap + 10 > rowWidth) {
            hint = {}; // No room: the text first.
            hintColumns = 0;
        }
        const auto room =
            rowWidth - 2 - (hintColumns ? hintColumns + hintGap : 0);
        auto text = highlighted(row.item->text, row.positions);
        if (textColumns(text) > room) {
            // The end is the most telling part of a path: cut the start.
            while (!text.empty() && textColumns(text) + 1 > room) {
                text.erase(text.begin());
            }
            text.insert(text.begin(), FString{"…", Palette::comment});
        }
        auto line = FString{" ", Palette::standard};
        line += text;
        if (hintColumns) {
            const auto hintStart = rowWidth - 1 - hintColumns;
            line += FString{std::string(hintStart - textColumns(line), ' '),
                            Palette::standard};
            line += FString{hint, Palette::comment};
        }
        const auto columns = textColumns(line);
        if (columns < rowWidth) {
            line += FString{std::string(rowWidth - columns, ' '),
                            Palette::standard};
        }
        _list.addLine(std::move(line), row.item->value);
        _shownValues.push_back(row.item->value);
    }
}

std::vector<std::string> QuickList::shownValues() const {
    return _shownValues;
}
