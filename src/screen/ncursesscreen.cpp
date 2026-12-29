#include "core/profiler.h"
#include "core/threadname.h"
#ifndef __EMSCRIPTEN__
#include "ncursesscreen.h"
#include "syntax/color.h"
#include "text/displaycolumns.h"
#include <cctype>
#include <climits>
#include <clocale>
#include <cstdio>
#include <cwchar>
#include <map>
#include <ncurses.h>

namespace {

struct KeyTranslation {
    Key key;
    Utf8Char text{};
    Modifiers modifiers = Modifiers::None;
};

//! Keys that starts with ^
const auto keytranslations = std::map<int, KeyTranslation>{
    {KEY_BACKSPACE, {Key::Backspace}},
    {10, {Key::Text, "\n"}},
    // Tab, which is also Ctrl+I: as the GUI sends it.
    {9, {Key::Tab, "\t"}},
    //    {KEY_ENTER, {Key::Return, "\n"}},
    {KEY_ENTER, {Key::Text, "\n"}},
    {32, {Key::Space, " "}},
    {KEY_DOWN, {Key::Down}},
    {KEY_UP, {Key::Up}},
    {KEY_LEFT, {Key::Left}},
    {KEY_RIGHT, {Key::Right}},
    {KEY_HOME, {Key::Home}},
    {KEY_END, {Key::End}},
    {KEY_NPAGE, {Key::PageDown}},
    {KEY_PPAGE, {Key::PageUp}},
    {27, {Key::Escape}},
    {KEY_CANCEL, {Key::Cancel}},
    {KEY_DC, {Key::Delete}},
    {KEY_STAB, {Key::Tab}},
    // Shift+Tab, as the GUI sends it.
    {KEY_BTAB, {Key::KeyCombination, '\t', Modifiers::Shift}},
    {KEY_F(1), {Key::F1}},
    {KEY_F(2), {Key::F2}},
    {KEY_F(3), {Key::F3}},
    {KEY_F(4), {Key::F4}},
    {KEY_F(5), {Key::F5}},
    {KEY_F(29), {Key::F5, {}, Modifiers::Ctrl}},  // Ctrl+F5 in xterm
    {KEY_F(20), {Key::F8, {}, Modifiers::Shift}}, // Shift+F8 in xterm
    {KEY_F(6), {Key::F6}},
    {KEY_F(7), {Key::F7}},
    {KEY_F(8), {Key::F8}},
    {KEY_F(9), {Key::F9}},
    {KEY_F(10), {Key::F10}},
    {KEY_F(11), {Key::F11}},
    {KEY_F(12), {Key::F12}},
};

void reducedPalette() {
    ::init_pair(Palette::standard, COLOR_WHITE, COLOR_BLACK);
    ::init_pair(Palette::selection, COLOR_BLUE, COLOR_WHITE);
    ::init_pair(Palette::statement, COLOR_RED, COLOR_BLACK);
    ::init_pair(Palette::identifier, COLOR_RED, COLOR_BLACK);
    ::init_pair(Palette::comment, COLOR_BLUE, COLOR_BLACK);
    ::init_pair(Palette::lineNumbers, COLOR_BLUE, COLOR_BLACK);
    ::init_pair(Palette::currentLine, COLOR_WHITE, COLOR_BLACK);
    ::init_pair(Palette::string, COLOR_YELLOW, COLOR_BLACK);
    ::init_pair(Palette::type, COLOR_RED, COLOR_BLACK);
    ::init_pair(Palette::error, COLOR_BLACK, COLOR_RED);
}

} // namespace

void NCursesScreen::init() {
    PROFILE_FUNCTION();
    // ncurses must know the terminal's multibyte locale before initscr().
    // Otherwise printw counts UTF-8 bytes as cells and the cursor drifts.
    std::setlocale(LC_CTYPE, "");
    ::initscr();
    // After Escape, ncurses waits this long for the rest of a key sequence
    // (an arrow key, ...); its default of a second made Escape feel stuck.
    ::set_escdelay(25);

    _tv.reset();

    if (!has_colors()) {
        _hasColors = false;
    }

    if (auto s = getenv("GJS_PATH");
        s && std::string{s}.find("drop-down") != std::string::npos) {
        // Special case for gnome drop down terminal
        _hasColors = false;
    }

    ::start_color();
    if (_hasColors) {
    }
    else {
        reducedPalette();
    }
    ::raw();
    ::keypad(stdscr, true);
    // Home and End as tmux and other terminals send them, which the
    // terminfo entry (xterm: \EOH, \EOF) does not list.
    for (auto [sequence, key] : {std::pair{"\033[1~", KEY_HOME},
                                 std::pair{"\033[7~", KEY_HOME},
                                 std::pair{"\033[H", KEY_HOME},
                                 std::pair{"\033[4~", KEY_END},
                                 std::pair{"\033[8~", KEY_END},
                                 std::pair{"\033[F", KEY_END}}) {
        if (::key_defined(sequence) <= 0) {
            ::define_key(sequence, key);
        }
    }
    // Keys with modifiers that ncurses knows only by their terminfo names:
    // Ctrl+PageDown and Ctrl+PageUp switch buffers (terminals send Ctrl+Tab
    // as Tab).
    struct Named {
        const char *name;
        Key key;
        Modifiers modifiers;
    };
    for (auto [name, key, modifiers] :
         {Named{"kNXT5", Key::PageDown, Modifiers::Ctrl},
          Named{"kPRV5", Key::PageUp, Modifiers::Ctrl},
          // Alt+arrows: back and forward, the find bar's history.
          Named{"kUP3", Key::Up, Modifiers::Alt},
          Named{"kDN3", Key::Down, Modifiers::Alt},
          Named{"kLFT3", Key::Left, Modifiers::Alt},
          Named{"kRIT3", Key::Right, Modifiers::Alt}}) {
        auto *sequence = ::tigetstr(const_cast<char *>(name));
        if (sequence && sequence != reinterpret_cast<char *>(-1)) {
            if (auto code = ::key_defined(sequence); code > 0) {
                _extraKeys[code] = KeyEvent{key, {}, modifiers};
            }
        }
    }
    ::noecho();

    // Presses, releases and moves with the button held, for dragging the
    // panel dividers. No click detection: a press is reported at once.
    // The wheel comes as buttons 4 and 5.
    mousemask(BUTTON1_PRESSED | BUTTON1_RELEASED | REPORT_MOUSE_POSITION |
                  BUTTON4_PRESSED | BUTTON5_PRESSED,
              nullptr);
    ::mouseinterval(0);
    // Ask the terminal for moves while a button is held (xterm mode 1002);
    // ncurses only turns on press and release reports.
    ::fputs("\033[?1002h", stdout);
    ::fflush(stdout);

    ::timeout(10);
}

namespace {

/// Equal text in equal formats; FString's == compares only the characters.
bool sameRow(const std::vector<std::pair<size_t, FString>> &a,
             const std::vector<std::pair<size_t, FString>> &b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        const auto &[ax, as] = a.at(i);
        const auto &[bx, bs] = b.at(i);
        if (ax != bx || as.size() != bs.size()) {
            return false;
        }
        for (size_t j = 0; j < as.size(); ++j) {
            if (as.at(j).c != bs.at(j).c || as.at(j).f != bs.at(j).f) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

void NCursesScreen::post(std::function<void()> f) {
    auto lock = std::lock_guard{_mutex};
    _threadQueue.push_back(std::move(f));
}

void NCursesScreen::draw(size_t x, size_t y, FStringView str) {
    PROFILE_FUNCTION();
    if (y >= _building.rows.size()) {
        _building.rows.resize(y + 1);
    }
    auto &row = _building.rows.at(y);
    // A piece from the start of the row covers what was drawn before it
    // (the screen buffer sends whole rows).
    if (!row || x == 0) {
        row.emplace();
    }
    row->emplace_back(x, FString{str.begin(), str.end()});
}

void NCursesScreen::refresh() {
    PROFILE_FUNCTION();
    // A frame has only the rows drawn since the last one. One the terminal
    // did not get to yet takes the new rows, so that none is lost.
    auto frame = std::move(_building);
    _building = {};
    _building.cursorX = frame.cursorX;
    _building.cursorY = frame.cursorY;
    auto lock = std::lock_guard{_mutex};
    if (!_ready || frame.clear) {
        _ready = std::move(frame);
        return;
    }
    auto &ready = *_ready;
    if (ready.rows.size() < frame.rows.size()) {
        ready.rows.resize(frame.rows.size());
    }
    for (size_t y = 0; y < frame.rows.size(); ++y) {
        if (frame.rows.at(y)) {
            ready.rows.at(y) = std::move(frame.rows.at(y));
        }
    }
    ready.cursorX = frame.cursorX;
    ready.cursorY = frame.cursorY;
}

void NCursesScreen::clear() {
    PROFILE_FUNCTION();
    _building.rows.clear();
    _building.clear = true;
}

void NCursesScreen::cursor(size_t x, size_t y) {
    PROFILE_FUNCTION();
    _building.cursorX = x;
    _building.cursorY = y;
}

void NCursesScreen::drawRow(size_t y, const Row &row) {
    _tv();
    const auto width = this->width();
    ::move(static_cast<int>(y), 0);
    ::clrtoeol();
    auto run = std::string{};
    for (const auto &[x, str] : row) {
        ::move(static_cast<int>(y), static_cast<int>(x));
        // Columns, not characters: a wide character takes two. The editor
        // expands its tabs; other views may still send them. Characters in
        // the same format are written together.
        auto format = FormatType{-1};
        auto flush = [&] {
            if (!run.empty()) {
                ::attron(COLOR_PAIR(format));
                ::addstr(run.c_str());
                ::attroff(COLOR_PAIR(format));
                run.clear();
            }
        };
        for (size_t tx = x, i = 0; i < str.size(); ++i) {
            const auto &c = str.at(i);
            const auto columns = c.c == '\t' ? _tabWidth : charColumns(c.c);
            if (tx + columns > width) {
                break;
            }
            if (c.f != format) {
                flush();
                format = c.f;
            }
            if (c.c == '\t') {
                run.append(_tabWidth, ' ');
            }
            else {
                run += std::string_view{c};
            }
            tx += columns;
        }
        flush();
    }
}

void NCursesScreen::render(const Frame &frame) {
    _tv();
    if (frame.clear) {
        ::clear();
        _shown.clear();
    }
    const auto height = this->height();
    _shown.resize(height);
    for (size_t y = 0; y < frame.rows.size() && y < height; ++y) {
        const auto &row = frame.rows.at(y);
        if (!row || sameRow(_shown.at(y), *row)) {
            continue; // Not drawn, or already on the terminal.
        }
        drawRow(y, *row);
        _shown.at(y) = *row;
    }
    ::move(static_cast<int>(frame.cursorY), static_cast<int>(frame.cursorX));
    ::refresh();
}

NCursesScreen::NCursesScreen()
    : _ncursesThread([this] {
        setThreadName("ncurses thread");
        init();
        _isRunning = true;
        loop();
    }) {
    PROFILE_FUNCTION();

    using namespace std::literals;

    while (!_isRunning) {
        std::this_thread::sleep_for(10ms);
    }
}

NCursesScreen::~NCursesScreen() {
    post([this] {
        ::fputs("\033[?1002l", stdout); // Turned on in init().
        ::fputs("\033[0 q", stdout);    // The terminal's own cursor again
        ::fflush(stdout);
        ::endwin();
        _isRunning = false;
    });

    _ncursesThread.join();
}

void NCursesScreen::subscribe(CallbackT f) {
    PROFILE_FUNCTION();
    {
        auto lock = std::lock_guard{_mutex};
        _callback = f;
    }

    auto r = ResizeEvent();
    r.width = ::COLS; // * 2; // TODO: Find out why * 2
    r.height = ::LINES;
    f({r});
}

Event NCursesScreen::getInput() {
    PROFILE_FUNCTION();
    _tv();
    wint_t input = 0;
    const auto result = get_wch(&input);
    if (result == ERR) {
        return NullEvent{};
    }
    const auto c = static_cast<int>(input);

    // Alt+letter comes as Escape and the letter at once: the same event as
    // the GUI's (Alt+C in the find bar), not an Escape.
    if (result == OK && c == 27) {
        ::timeout(0);
        wint_t next = 0;
        const auto nextResult = get_wch(&next);
        ::timeout(10);
        if (nextResult == OK && (next == '\n' || next == '\r')) {
            return KeyEvent{Key::KeyCombination, '\n', Modifiers::Alt};
        }
        if (nextResult == OK && next < 128 &&
            std::isalnum(static_cast<int>(next))) {
            return KeyEvent{
                Key::KeyCombination,
                static_cast<char>(std::toupper(static_cast<int>(next))),
                Modifiers::Alt};
        }
        if (nextResult == KEY_CODE_YES) {
            ::ungetch(static_cast<int>(next)); // A key, such as an arrow
        }
        else if (nextResult == OK) {
            ::unget_wch(static_cast<wchar_t>(next));
        }
        return KeyEvent{Key::Escape};
    }

    if (result == KEY_CODE_YES && c == KEY_RESIZE) {
        ::endwin();
        ::refresh();
        ::clear();
        init();
        // The terminal is empty: what it showed is drawn again, as the
        // editor sends only rows that change (and nothing when its size
        // stays the same).
        _shown.resize(std::min(_shown.size(), height()));
        for (size_t y = 0; y < _shown.size(); ++y) {
            drawRow(y, _shown.at(y));
        }
        ::refresh();
        auto r = ResizeEvent();
        r.width = ::COLS; // * 2; // TODO: Find out why * 2
        r.height = ::LINES;
        return r;
    }

    if (result == KEY_CODE_YES && c == KEY_MOUSE) {
        MEVENT event;
        getmouse(&event);

        if (event.id == -1) {
            return NullEvent{};
        }

        if (event.bstate & BUTTON4_PRESSED) {
            return MouseWheelEvent{event.x, event.y, 1};
        }
        if (event.bstate & BUTTON5_PRESSED) {
            return MouseWheelEvent{event.x, event.y, -1};
        }
        if (event.bstate & BUTTON1_PRESSED) {
            return MouseDownEvent{1, event.x, event.y};
        }
        if (event.bstate & BUTTON1_RELEASED) {
            return MouseUpEvent{1, event.x, event.y};
        }
        if (event.bstate & REPORT_MOUSE_POSITION) {
            return MouseMoveEvent{1, event.x, event.y};
        }
        return NullEvent{};
    }

    if (result == KEY_CODE_YES && c == 409) { // Seems to come with scroll wheel
        return NullEvent{};
    }

    else if (auto f = _extraKeys.find(c);
             result == KEY_CODE_YES && f != _extraKeys.end()) {
        return f->second;
    }
    else if (auto f = keytranslations.find(c);
             f != keytranslations.end() &&
             (result == KEY_CODE_YES || c < 128)) {
        return KeyEvent{f->second.key, f->second.text, f->second.modifiers};
    }
    else if (c < 27) { // ctrl-characters
        // ctrl+backspace -> 8
        if (c == 8) {
            return KeyEvent{Key::KeyCombination, '\b', Modifiers::Ctrl};
        }

        // Note that ctrl+space -> 0
        return KeyEvent{Key::KeyCombination,
                        c == 0 ? ' ' : static_cast<char>(c + 'A' - 1),
                        Modifiers::Ctrl};
    }
    else if (c >= 28 && c <= 31) {
        // For some reason ctrl+shift+7 is 31
        return KeyEvent{Key::KeyCombination,
                        static_cast<char>('4' + c - 28),
                        Modifiers::Ctrl};
    }
    else if (result == OK) {
        // get_wch returns a Unicode character, not one byte of UTF-8.
        char bytes[MB_LEN_MAX] = {};
        std::mbstate_t state{};
        const auto count =
            std::wcrtomb(bytes, static_cast<wchar_t>(input), &state);
        if (count == static_cast<size_t>(-1) || count > 4) {
            return NullEvent{};
        }
        return KeyEvent{Key::Text, Utf8Char{std::string_view{bytes, count}}};
    }
    return NullEvent{};
}

size_t NCursesScreen::width() const {
    return static_cast<size_t>(::COLS);
}

size_t NCursesScreen::height() const {
    return static_cast<size_t>(::LINES);
}

void NCursesScreen::title(std::string title) {
    // Not implemented
}

void NCursesScreen::palette(const Palette &palette) {
    PROFILE_FUNCTION();
    // A copy for the ncurses thread, which owns _palette.
    post([this, palette] {
        _tv();
        _palette = palette;
        _palette.update(*this);
    });
}

void NCursesScreen::cursorStyle(CursorStyle style) {
    PROFILE_FUNCTION();
    if (_currentCursor == style) {
        return;
    }
    _currentCursor = style;
    // DECSCUSR (most terminals): 2 block, 4 underline, 6 bar, all steady.
    auto code = 2;
    switch (style) {
    case CursorStyle::Underline:
        code = 4;
        break;
    case CursorStyle::Beam:
        code = 6;
        break;
    case CursorStyle::Block:
    case CursorStyle::Hidden:
        code = 2;
        break;
    }
    post([code] {
        ::fprintf(stdout, "\033[%d q", code);
        ::fflush(stdout);
    });
}

size_t NCursesScreen::addStyle(const Color &fg, const Color &bg, size_t index) {
    PROFILE_FUNCTION();
    _tv();
    if (!_hasColors) {
        return 1;
    }

    ++_lastColor;

    ::init_color(_lastColor,
                 fg.r() * 1000 / 255,
                 fg.g() * 1000 / 255,
                 fg.b() * 1000 / 255);

    ++_lastColor;

    ::init_color(_lastColor,
                 bg.r() * 1000 / 255,
                 bg.g() * 1000 / 255,
                 bg.b() * 1000 / 255);

    if (index == std::numeric_limits<size_t>::max()) {
        ++_lastStyle;
        ::init_pair(_lastStyle, _lastColor - 1, _lastColor);
        return _lastStyle;
    }
    else {
        ::init_pair(index, _lastColor - 1, _lastColor);
        return index;
    }
}

void NCursesScreen::loop() {
    PROFILE_FUNCTION();
    using namespace std::literals;
    for (; _isRunning;) {

        auto list = EventListT{};

        for (Event e; e = getInput(), !std::holds_alternative<NullEvent>(e);) {
            list.push_back(std::move(e));
        }

        auto tasks = std::deque<std::function<void()>>{};
        auto frame = std::optional<Frame>{};
        auto callback = CallbackT{};
        {
            auto lock = std::lock_guard{_mutex};
            tasks.swap(_threadQueue);
            frame.swap(_ready);
            callback = _callback;
        }

        if (callback && !list.empty()) {
            callback(std::move(list));
        }

        // Palette changes first: the frame may use them.
        for (auto &task : tasks) {
            task();
        }
        if (frame && _isRunning) {
            render(*frame);
        }

        std::this_thread::sleep_for(1ms);
    }
}

#endif
