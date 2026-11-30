
#include "screen/bufferedscreen.h"
#include "screen/iscreen.h"
#include "text/displaycolumns.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace {

/// The second column of a wide character. 0xFF never starts a UTF-8
/// character, so no drawn text is mistaken for it.
constexpr char continuationByte = '\xff';

bool isContinuation(const FChar &c) {
    return c.c.front() == continuationByte;
}

/// The same characters in the same formats (FString's == compares only the
/// characters).
bool sameCells(const FString &a, const FString &b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (a.at(i).c != b.at(i).c || a.at(i).f != b.at(i).f) {
            return false;
        }
    }
    return true;
}

} // namespace

// The screen as one cell per column, like the terminal and the GUI: a wide
// character takes its cell and a continuation cell after it, and combining
// marks are kept beside the cell they belong to. Rows without either are
// sent as they are; this is drawn for every view on every frame, so plain
// text takes a fast path.
struct BufferedScreen::Canvas {
    struct Line {
        FString cells;
        /// Has (or had) wide characters or combining marks, and needs the
        /// slow path when it is sent.
        bool special = false;
        /// Combining marks drawn after the cell at `first`.
        std::vector<std::pair<size_t, FChar>> marks;
    };

    std::vector<Line> lines;
    /// Each row as last sent to the screen behind: refresh() sends only the
    /// rows that differ (that screen keeps what it was sent). Empty: send
    /// them all.
    std::vector<Line> sent;
    size_t width = 0;
    size_t height = 0;
    size_t _cursorX = 0, _cursorY = 0;
    std::string title;
    FString row; // Reused when a row is sent without its continuations.

    bool isRefreshing = false;

    void resize(size_t width, size_t height) {
        if (width == this->width && height == this->height) {
            return;
        }
        lines.resize(height);

        for (auto &line : lines) {
            line.cells.resize(width, ' ');
            // Marks past the new width are dropped when the row is sent.
        }

        this->width = width;
        this->height = height;
        sent.clear(); // The screen behind is cleared or resized too.
    }

    void draw(size_t x, size_t y, FStringView str) {
        if (y >= lines.size()) {
            return;
        }

        auto &line = lines.at(y);
        auto &cells = line.cells;
        const auto end = cells.size();
        if (x >= end) {
            return;
        }
        const auto oldMarks = line.marks.size();

        // Drawing over the second half of a wide character: the half before
        // is left alone, so it becomes a space.
        if (isContinuation(cells.at(x)) && x > 0) {
            cells.at(x - 1) = FChar{' ', cells.at(x - 1).f};
        }

        auto *out = cells.data();
        const auto *in = str.data();
        const auto *inEnd = in + str.size();
        auto column = x;
        while (in != inEnd && column < end) {
            // ASCII, the common case, as it is.
            const auto room =
                std::min(static_cast<size_t>(inEnd - in), end - column);
            const auto *runEnd = in + room;
            const auto *ascii = in;
            while (ascii != runEnd && !(ascii->c.front() & 0x80)) {
                ++ascii;
            }
            std::copy(in, ascii, out + column);
            column += static_cast<size_t>(ascii - in);
            in = ascii;
            if (in == inEnd || column >= end) {
                break;
            }
            const auto &c = *in++;
            const auto columns = charColumns(c.c);
            if (columns == 0) {
                // A combining mark, after the cell drawn before it.
                if (column > x) {
                    line.marks.emplace_back(column - 1, c);
                    line.special = true;
                }
                continue;
            }
            if (columns == 2) {
                if (column + 1 >= end) {
                    // Half of it would be outside the screen.
                    out[column++] = FChar{' ', c.f};
                    break;
                }
                out[column] = c;
                out[column + 1] = FChar{continuationByte, c.f};
                column += 2;
                line.special = true;
                continue;
            }
            out[column++] = c;
        }

        // Drawing over the first half of a wide character: the second half
        // is left, as a space.
        if (column < end && isContinuation(cells.at(column))) {
            cells.at(column) = FChar{' ', cells.at(column).f};
        }

        // Marks on the cells drawn over are gone.
        if (oldMarks) {
            auto &marks = line.marks;
            auto keep = std::remove_if(
                marks.begin(),
                marks.begin() + static_cast<std::ptrdiff_t>(oldMarks),
                [&](const auto &mark) {
                    return mark.first >= x && mark.first < column;
                });
            marks.erase(keep,
                        marks.begin() + static_cast<std::ptrdiff_t>(oldMarks));
        }
    }

    void fill(FChar color) {
        for (auto &line : lines) {
            for (auto &c : line.cells) {
                c = color;
            }
            line.special = false;
            line.marks.clear();
        }
    }

    void send(IScreen &screen, size_t y, Line &line) {
        if (!line.special) {
            screen.draw(0, y, line.cells);
            return;
        }
        auto &marks = line.marks;
        std::stable_sort(
            marks.begin(), marks.end(), [](const auto &a, const auto &b) {
                return a.first < b.first;
            });
        row.clear();
        row.reserve(line.cells.size() + marks.size());
        auto special = !marks.empty();
        auto mark = marks.begin();
        auto &cells = line.cells;
        // Copied in runs between the continuations and the marks.
        size_t runStart = 0;
        auto copyRun = [&](size_t to) {
            row.insert(row.end(),
                       cells.begin() + static_cast<std::ptrdiff_t>(runStart),
                       cells.begin() + static_cast<std::ptrdiff_t>(to));
        };
        for (size_t column = 0; column < cells.size(); ++column) {
            if (isContinuation(cells.at(column))) {
                copyRun(column);
                runStart = column + 1;
                special = true;
                continue;
            }
            if (mark != marks.end() && mark->first == column) {
                copyRun(column + 1);
                runStart = column + 1;
                for (; mark != marks.end() && mark->first == column; ++mark) {
                    row.emplace_back(mark->second.c).f = mark->second.f;
                }
            }
        }
        copyRun(cells.size());
        // Back to the fast path once the wide characters are drawn over.
        line.special = special;
        screen.draw(0, y, row);
    }

    static bool sameLine(const Line &a, const Line &b) {
        if (a.special != b.special || a.marks.size() != b.marks.size() ||
            !sameCells(a.cells, b.cells)) {
            return false;
        }
        for (size_t i = 0; i < a.marks.size(); ++i) {
            if (a.marks[i].first != b.marks[i].first ||
                a.marks[i].second.c != b.marks[i].second.c ||
                a.marks[i].second.f != b.marks[i].second.f) {
                return false;
            }
        }
        return true;
    }

    void refresh(IScreen &screen) {
        if (sent.size() != lines.size()) {
            sent.assign(lines.size(), Line{});
            for (size_t y = 0; y < lines.size(); ++y) {
                send(screen, y, lines.at(y));
                sent.at(y) = lines.at(y);
            }
        }
        else {
            for (size_t y = 0; y < lines.size(); ++y) {
                if (sameLine(lines.at(y), sent.at(y))) {
                    continue; // The screen behind still shows it.
                }
                send(screen, y, lines.at(y));
                sent.at(y) = lines.at(y);
            }
        }

        screen.cursor(_cursorX, _cursorY);
        screen.refresh();
    }
};

BufferedScreen::BufferedScreen(IScreen *screen)
    : _backend(screen)
    , _canvas(std::make_unique<Canvas>()) {}

BufferedScreen::~BufferedScreen() = default;

void BufferedScreen::draw(size_t x, size_t y, FStringView str) {
    _tv();
    _canvas->draw(x, y, str);
}

void BufferedScreen::refresh() {
    _tv();
    _canvas->refresh(*_backend);
}

void BufferedScreen::clear() {
    _tv();
    _canvas->fill(' ');
}

void BufferedScreen::cursor(size_t x, size_t y) {
    _tv();
    _canvas->_cursorX = x;
    _canvas->_cursorY = y;
}

void BufferedScreen::title(std::string title) {
    if (_canvas->title != title) {
        _canvas->title = title;
        _backend->title(title);
    }
}

void BufferedScreen::palette(const Palette &palette) {
    _canvas->sent.clear(); // New colours: everything again.
    _backend->palette(palette);
}

size_t BufferedScreen::addStyle(const Color &foreground,
                                const Color &background,
                                size_t index) {
    return _backend->addStyle(foreground, background, index);
}

void BufferedScreen::cursorStyle(CursorStyle style) {
    _tv();
    _backend->cursorStyle(style);
}

void BufferedScreen::subscribe(CallbackT f) {
    _backend->subscribe([this, f](EventListT list) {
        // TODO: Just send a resize event with the size built in
        for (auto &event : list) {
            if (auto k = std::get_if<ResizeEvent>(&event)) {
                _canvas->resize(k->width, k->height);
            }
        }
        f(std::move(list)); //
    });
}

void BufferedScreen::unsubscribe() {
    _backend->unsubscribe();
}

std::string BufferedScreen::clipboardData() {
    return _backend->clipboardData();
}

void BufferedScreen::clipboardData(std::string text) {
    _backend->clipboardData(text);
}
