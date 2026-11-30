#include "views/welcomeview.h"
#include "core/os.h"
#include "modes/humanmode.h"
#include "screen/iscreen.h"
#include "script/standardcommands.h"
#include "syntax/palette.h"
#include "text/fstring.h"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr auto art = std::array<std::string_view, 5>{
    R"(                     _ _ _   )",
    R"(  _ __ ___   ___  __| (_) |_ )",
    R"( | '_ ` _ \ / _ \/ _` | | __|)",
    R"( | | | | | |  __/ (_| | | |_ )",
    R"( |_| |_| |_|\___|\__,_|_|\__|)",
};

/// The shortcuts to know first, most important first: shown as long as
/// there is room.
struct Shortcut {
    std::string_view command;
    std::string_view description;
};

constexpr auto shortcuts = std::array<Shortcut, 7>{{
    {"command_palette", "all commands"},
    {"show_locator", "open a file"},
    {"toggle_sidebar", "the file tree"},
    {"focus_sidebar", "between the tree and the editor"},
    {"find_in_project", "find in all files"},
    {"next_buffer", "the next open file"},
    {"close_buffer", "close the file"},
}};

/// The keys a browser keeps for itself: their commands are in the palette.
bool isTakenByBrowser(const std::string &key) {
    if constexpr (getOs() != Os::Emscripten) {
        return false;
    }
    return key == "Ctrl+W" || key == "Ctrl+T" || key == "Ctrl+N";
}

/// The first of a command's shortcuts ("Ctrl+O, Ctrl+K": "Ctrl+O").
std::string firstShortcut(std::string_view command) {
    auto keys =
        StandardCommands::get().shortcutDescription(std::string{command});
    return keys.substr(0, keys.find(", "));
}

} // namespace

void WelcomeView::draw(IScreen &screen) {
    // One background over the editor (also where the text area is shaded
    // past its column limit).
    const auto fill = FString{width(), FChar{' ', Palette::standard}};
    for (size_t row = 0; row < height(); ++row) {
        screen.draw(x(), y() + row, fill);
    }
    const auto human = _isHuman();
    auto rows = std::vector<FString>{};
    auto buttonRow = size_t{0};

    const auto showArt = height() >= art.size() + 6;
    if (showArt) {
        for (auto line : art) {
            rows.push_back(FString{std::string{line}, Palette::statement});
        }
        rows.emplace_back();
    }
    if (!_note.empty()) {
        rows.push_back(FString{_note, Palette::string});
        rows.emplace_back();
    }
    rows.push_back(FString{human ? "human mode: typing types"
                                 : "vim mode: i to type, Escape for commands",
                           Palette::standard});
    rows.emplace_back();
    buttonRow = rows.size();
    rows.push_back(
        FString{human ? "[ Switch to vim mode ]" : "[ Switch to human mode ]",
                Palette::selection});
    rows.emplace_back();

    // Keys right-aligned in a column, the descriptions after them.
    auto keys = std::vector<std::pair<std::string, std::string_view>>{};
    for (auto &shortcut : shortcuts) {
        auto key = firstShortcut(shortcut.command);
        if (key.empty()) {
            continue;
        }
        if (isTakenByBrowser(key)) {
            key = "palette";
        }
        keys.emplace_back(std::move(key), shortcut.description);
    }
    auto keyWidth = size_t{0};
    for (auto &[key, description] : keys) {
        keyWidth = std::max(keyWidth, key.size());
    }
    for (auto &[key, description] : keys) {
        auto row = FString{std::string(keyWidth - key.size(), ' ') + key,
                           Palette::identifier};
        row += FString{"  " + std::string{description}, Palette::comment};
        rows.push_back(std::move(row));
    }
    rows.emplace_back();
    rows.push_back(FString{"help in the palette tells more", Palette::comment});

    // As many as fit, centred; the text rows left-aligned with each other.
    rows.resize(std::min(rows.size(), height()));
    auto blockWidth = size_t{0};
    for (auto &row : rows) {
        blockWidth = std::max(blockWidth, row.size());
    }
    const auto left =
        x() + (width() > blockWidth ? (width() - blockWidth) / 2 : 0);
    const auto top = y() + (height() - rows.size()) / 2;
    _buttonWidth = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        auto row = rows.at(i);
        if (row.size() > width()) {
            row = FString{row.substr(0, width())};
        }
        // The art and the button centred on their own.
        auto column = left;
        if ((showArt && i < art.size()) || i == buttonRow) {
            column =
                x() + (width() > row.size() ? (width() - row.size()) / 2 : 0);
        }
        if (i == buttonRow) {
            _buttonX = column;
            _buttonY = top + i;
            _buttonWidth = row.size();
        }
        if (!row.empty()) {
            screen.draw(column, top + i, row);
        }
    }
}

bool WelcomeView::isButton(int x, int y) const {
    return _buttonWidth > 0 && y == static_cast<int>(_buttonY) &&
           x >= static_cast<int>(_buttonX) &&
           x < static_cast<int>(_buttonX + _buttonWidth);
}
