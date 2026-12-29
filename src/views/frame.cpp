#include "views/frame.h"
#include "screen/iscreen.h"
#include "syntax/palette.h"
#include "text/displaycolumns.h"
#include <string>
#include <string_view>

void drawFrame(IScreen &screen,
               size_t x,
               size_t y,
               size_t width,
               size_t height,
               bool ascii,
               const FString &title) {
    if (width < 2 || height < 2) {
        return;
    }
    const auto inner = width - 2;
    auto line = [&](std::string_view left,
                    std::string_view fill,
                    std::string_view right) {
        auto ret = std::string{left};
        for (size_t i = 0; i < inner; ++i) {
            ret += fill;
        }
        ret += right;
        return FString{ret, Palette::lineNumbers};
    };

    screen.draw(x, y, ascii ? line("+", "-", "+") : line("┌", "─", "┐"));
    if (!title.empty() && inner > 4) {
        // " title " after the corner and one line, cut to fit.
        auto text = FString{" ", Palette::lineNumbers};
        text += visibleColumns(title, 0, inner - 4);
        text += FString{" ", Palette::lineNumbers};
        screen.draw(x + 2, y, text);
    }
    const auto side = FString{ascii ? "|" : "│", Palette::lineNumbers};
    for (size_t row = 1; row + 1 < height; ++row) {
        screen.draw(x, y + row, side);
        screen.draw(x + width - 1, y + row, side);
    }
    screen.draw(
        x, y + height - 1, ascii ? line("+", "-", "+") : line("└", "─", "┘"));
}
