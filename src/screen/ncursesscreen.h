#pragma once

#ifndef __EMSCRIPTEN__

#include "core/threadvalidation.h"
#include "screen/iscreen.h"
#include "syntax/palette.h"
#include "text/fstring.h"
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

/// The terminal, through ncurses, which runs on a thread of its own.
///
/// The editor's thread collects a frame (draw, cursor) and hands it over at
/// refresh(); the ncurses thread draws the latest frame it got, only the
/// rows that changed since the one before. Everything shared between the
/// threads is behind `_mutex`.
class NCursesScreen : public IScreen {
public:
    void draw(size_t x, size_t y, FStringView str) override;

    void refresh() override;
    void clear() override;
    void cursor(size_t x, size_t y) override;

    NCursesScreen();
    NCursesScreen(const NCursesScreen &) = delete;
    NCursesScreen(NCursesScreen &&) = delete;
    NCursesScreen &operator=(const NCursesScreen &) = delete;
    NCursesScreen &operator=(NCursesScreen &&) = delete;

    ~NCursesScreen() override;

    void subscribe(CallbackT f) override;

    void unsubscribe() override {
        auto lock = std::lock_guard{_mutex};
        _callback = {};
    }

    size_t width() const;
    size_t height() const;
    void title(std::string title) override;

    void palette(const Palette &palette) override;

    void cursorStyle(CursorStyle) override;

    std::string clipboardData() override {
        return "";
    }

    void clipboardData(std::string) override {}

private:
    Event getInput();

    void init();

    bool _hasColors = true;

    Palette _palette;

    size_t _tabWidth = 3;

    size_t _lastStyle = Palette::firstFree - 1; // Below: the palette's
    size_t _lastColor = 16;

    CursorStyle _currentCursor = CursorStyle::Block;

    /// Keys found at start (see init): ncurses code to event.
    std::map<int, KeyEvent> _extraKeys;

    ThreadValidation _tv{"ncurses thread"};

    std::atomic<bool> _isRunning = false;

    /// The text of one row, as drawn: where each piece starts. Usually one
    /// piece at 0 with the whole row (see BufferedScreen).
    using Row = std::vector<std::pair<size_t, FString>>;

    /// The rows drawn since the last frame; the others stay as they are on
    /// the terminal (BufferedScreen sends only the rows that changed).
    struct Frame {
        std::vector<std::optional<Row>> rows;
        size_t cursorX = 0;
        size_t cursorY = 0;
        bool clear = false; ///< Clear the terminal before drawing
    };

    Frame _building; ///< The editor's thread only

    std::mutex _mutex;
    std::optional<Frame> _ready;                    ///< Behind _mutex
    std::deque<std::function<void()>> _threadQueue; ///< Behind _mutex
    CallbackT _callback;                            ///< Behind _mutex

    std::vector<Row> _shown; ///< The ncurses thread only: on the terminal

    /// Last: it starts in the constructor, and uses the members above.
    std::thread _ncursesThread;

    /// Runs `f` on the ncurses thread, before the next frame is drawn.
    void post(std::function<void()> f);
    /// Draws `frame` on the ncurses thread.
    void render(const Frame &frame);
    void drawRow(size_t y, const Row &row);

    //! @see IScreen interface
    size_t addStyle(const Color &fg, const Color &bg, size_t index) override;

    void loop();
};

#endif
