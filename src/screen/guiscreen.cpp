#include "guiscreen.h"
// clang-format off
#include "screen/sdlppcompat.h" // Before sdlpp's headers
// clang-format on
#include "core/profiler.h"
#include "core/threadname.h"
#include "sdlpp/rect.hpp"
#include "sdlpp/surface.hpp"
#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "SDL2/SDL_keyboard.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#endif
#include "core/os.h"
#include "core/threadvalidation.h"
#include "files/fontlocator.h"
#include "matrixscreen.h"
#include "screen/ipixelsource.h"
#include "screen/iscreen.h"
#include "sdlpp/events.hpp"
#include "sdlpp/keyboard.hpp"
#include "sdlpp/render.hpp"
#include "sdlpp/window.hpp"
#include "syntax/color.h"
#include "syntax/palette.h"
#include "text/displaycolumns.h"
#include "text/fstringview.h"
#include "text/position.h"
#include <array>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace {

const auto keyMap = std::array<std::pair<int, Key>, 24>{{
    {SDLK_UNKNOWN, Key::Unknown},
    {SDLK_ESCAPE, Key::Escape},
    {SDLK_UP, Key::Up},
    {SDLK_DOWN, Key::Down},
    {SDLK_LEFT, Key::Left},
    {SDLK_RIGHT, Key::Right},
    {SDLK_HOME, Key::Home},
    {SDLK_END, Key::End},
    {SDLK_PAGEUP, Key::PageUp},
    {SDLK_PAGEDOWN, Key::PageDown},
    {SDLK_BACKSPACE, Key::Backspace},
    {SDLK_DELETE, Key::Delete},
    {SDLK_F1, Key::F1},
    {SDLK_F2, Key::F2},
    {SDLK_F3, Key::F3},
    {SDLK_F4, Key::F4},
    {SDLK_F5, Key::F5},
    {SDLK_F6, Key::F6},
    {SDLK_F7, Key::F7},
    {SDLK_F8, Key::F8},
    {SDLK_F9, Key::F9},
    {SDLK_F10, Key::F10},
    {SDLK_F11, Key::F11},
    {SDLK_F12, Key::F12},
}};

// Characters that does also insert text
const auto specialCharactersMap = std::array<std::pair<int, KeyEvent>, 3>{{
    {SDLK_RETURN, KeyEvent{Key::Text, "\n"}},
    {SDLK_TAB, KeyEvent{Key::Tab, "\t"}},
    {SDLK_SPACE, KeyEvent{Key::Space, " "}},
}};

KeyEvent keycodeToMeditKey(SDL_KeyboardEvent event) {
    // Text input is handled separately by matgui

    auto sym = event.keysym.sym;

    for (auto pair : keyMap) {
        if (pair.first == sym) {
            return KeyEvent{pair.second};
        }
    }

    for (auto pair : specialCharactersMap) {
        if (pair.first == sym) {
            return pair.second;
        }
    }

    if (sym < 255 && (std::isalnum(sym) || isspace(sym))) {
        return KeyEvent{Key::KeyCombination,
                        static_cast<char>(std::toupper(sym))};
    }

    return Key::Unknown;
}

bool shouldIgnoreTextInput(char c) {
    switch (c) {
    case '\n':
    case ' ':
        return true;
    default:
        return false;
    }
}

/// Ctrl and Alt in `modState`: the key event's own, as it was pressed (the
/// state now may differ: in a browser events are read once a frame).
Modifiers getModState(Uint16 modState) {

    bool ctrl = modState & (KMOD_LCTRL | KMOD_RCTRL);
    bool alt = modState & (KMOD_LALT | KMOD_RALT);

    return static_cast<Modifiers>(
        static_cast<int>(ctrl ? Modifiers::Ctrl : Modifiers::None) |
        static_cast<int>(alt ? Modifiers::Alt : Modifiers::None));
}

bool isNumericKey(SDL_Scancode code) {
    return code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0;
}

/// False for SDL's offscreen and dummy drivers, unless the user asked for one
/// with SDL_VIDEODRIVER.
bool hasVisibleVideoDriver() {
    const auto *driver = SDL_GetCurrentVideoDriver();
    if (!driver) {
        return false;
    }
    const auto name = std::string_view{driver};
    if (name != "offscreen" && name != "dummy") {
        return true;
    }
    const auto *requested = std::getenv("SDL_VIDEODRIVER");
    return requested && name == requested;
}

} // namespace

/// The rendering and gui is running on one thread and assumes the application
/// calls from one single thread
struct GuiScreen : public virtual IGuiScreen, public virtual IPixelSource {
    std::vector<FString> lines;
    std::vector<FString> shownLines;
    std::mutex refreshMutex;
    std::mutex _functionMutex;
    CursorStyle _cursorStyle = CursorStyle::Block;
    size_t _width = 0;
    size_t _height = 0;
    size_t pixelWidth = 0;
    size_t pixelHeight = 0;
    Position _cursorPos;

    sdl::Window _window;
    sdl::Renderer _renderer;
    std::optional<matscreen::MatrixScreen>
        _screen; // Optional because it needs to be initialized later

    IGuiScreen::CallbackT _callback;

    // Function calls that is going to be called on the gui thread
    std::vector<std::function<void()>> _functionList;

    struct Style {
        sdl::Color fg = sdl::White;
        sdl::Color bg = {};
    };

    std::vector<Style> _styles;
    std::thread _thread;

    bool _isRunning = true;
    bool _shouldRefresh = true;

    ThreadValidation _tv{"gui screen"};

    /// Mutex used in creation to make sure some functions used for setup is not
    /// accessed to early
    // std::mutex _createMutex;

    Palette _palette;

    /// Pixels in the canvas for each pixel on the page (in a browser).
    double _pixelRatio = 1;

    GuiScreen(const GuiScreen &) = delete;
    GuiScreen(GuiScreen &&) = delete;
    GuiScreen &operator=(const GuiScreen &) = delete;
    GuiScreen &operator=(GuiScreen &&) = delete;

    GuiScreen(int width, int height, int fontSize) {
#ifdef __EMSCRIPTEN__
        // One thread: set up now; the page's main loop calls step().
        if (auto error = setup(width, height, fontSize)) {
            throw std::runtime_error{"could not open a window: " + *error};
        }
#else
        auto createMutex = std::mutex{};
        bool initialized = false;
        auto error = std::optional<std::string>{};
        auto createCondition = std::condition_variable{};

        _thread = std::thread([this,
                               width,
                               height,
                               fontSize,
                               &initialized,
                               &error,
                               &createCondition,
                               &createMutex] {
            _tv.reset();
            setThreadName("gui screen");
            // Rendering context needs to be created on the same thread as
            // it is used
            auto failed = setup(width, height, fontSize);
            {
                auto lock = std::lock_guard{createMutex};
                error = failed;
                initialized = true;
                createCondition.notify_one();
            }
            if (!failed) {
                loop();
            }
        });

        {
            auto lock = std::unique_lock{createMutex};
            createCondition.wait(lock, [&initialized] { return initialized; });
        }
        if (error) {
            _thread.join();
            throw std::runtime_error{"could not open a window: " + *error};
        }
#endif
    }

    /// The window, renderer and font; the error if there is none.
    std::optional<std::string> setup(int width, int height, int fontSize) {
        _window = sdl::Window{"medit",
                              SDL_WINDOWPOS_CENTERED,
                              SDL_WINDOWPOS_CENTERED,
                              width * 8,
                              height * 8,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN};
        auto fail = [&](std::string message) {
            _renderer.reset();
            _window.reset();
            return std::optional{std::move(message)};
        };
        if (!_window.get()) {
            return fail(SDL_GetError());
        }
        if (!hasVisibleVideoDriver()) {
            // SDL falls back to an invisible driver when there is no
            // display (e.g. a stale DISPLAY over SSH), which would leave
            // the editor running where nobody can see it.
            const auto *driver = SDL_GetCurrentVideoDriver();
            return fail(std::string{"no display found (SDL video driver: "} +
                        (driver ? driver : "none") + ")");
        }
        // Any driver (-1) that is accelerated; not waiting for vsync.
        _renderer = sdl::Renderer{_window, -1, SDL_RENDERER_ACCELERATED};
        if (!_renderer.get()) {
            return fail(SDL_GetError());
        }
        sdl::startTextInput();
#ifdef __EMSCRIPTEN__
        // As many pixels as the screen has (devicePixelRatio): sharp text
        // on high resolution screens, as large as elsewhere.
        _pixelRatio = std::max(
            EM_ASM_DOUBLE({ return window.devicePixelRatio || 1; }), 1.0);
        fontSize = static_cast<int>(fontSize * _pixelRatio + 0.5);
#endif
        _screen.emplace(width, height, fontPath(), fontSize);
        // For the characters the main font lacks (data/DejaVu, or the
        // system's).
        if (auto fallback = findFont("DejaVuSansMono"); !fallback.empty()) {
            _screen->cache.fallbackFont(fallback.string());
        }
        _styles.resize(16);
        resizeInternal(width, height);
#ifdef __EMSCRIPTEN__
        // The whole page, and again when the browser window changes size.
        fitBrowserWindow();
        emscripten_set_resize_callback(
            EMSCRIPTEN_EVENT_TARGET_WINDOW,
            this,
            false,
            [](int, const EmscriptenUiEvent *, void *data) -> EM_BOOL {
                static_cast<GuiScreen *>(data)->fitBrowserWindow();
                return false;
            });
#endif
        return std::nullopt;
    }

#ifdef __EMSCRIPTEN__
    /// Text pasted in the browser since the last call (web/shell.html keeps
    /// it from the page's paste event).
    std::optional<std::string> browserPaste() {
        // clang-format off (it would split JavaScript's operators)
        const auto size = EM_ASM_INT({
            var text = Module.meditPaste;
            return text == null ? -1 : lengthBytesUTF8(text) + 1;
        });
        // clang-format on
        if (size < 0) {
            return std::nullopt;
        }
        auto text = std::string(static_cast<size_t>(size), '\0');
        // clang-format off
        EM_ASM({
            stringToUTF8(Module.meditPaste, $0, $1);
            Module.meditPaste = null;
        }, text.data(), size);
        // clang-format on
        text.resize(static_cast<size_t>(size - 1));
        return text;
    }

    /// The canvas' pixels as many as it takes on the page (its size comes
    /// from the page's style: the whole window or a box), the cells
    /// following.
    void fitBrowserWindow() {
        const auto w = EM_ASM_INT({ return Module.canvas.clientWidth; });
        const auto h = EM_ASM_INT({ return Module.canvas.clientHeight; });
        if (w <= 0 || h <= 0) {
            return;
        }
        // The canvas' pixels; the page's style keeps it the window's size.
        _window.size(static_cast<int>(w * _pixelRatio),
                     static_cast<int>(h * _pixelRatio));
        simulateWindowResizeEvent();
    }
#endif

    ~GuiScreen() override {
#ifndef __EMSCRIPTEN__
        // Just make the guiloop run and exit, and class is
        // specified to avoid virtual function call in destructor
        GuiScreen::refresh();
        stop();
        _thread.join();
#endif
    }

    void stop() {
        _isRunning = false;
    }

    // Save data to be drawn
    void draw(size_t x, size_t y, FStringView str) override {
        auto l = std::lock_guard{refreshMutex};
        if (y >= lines.size()) {
            return;
        }

        // One cell per column: a wide character takes two, the second
        // blank in its style; combining marks take none and are not shown.
        auto &line = lines.at(y);
        auto cell = x;
        for (size_t i = 0; i < str.size(); ++i) {
            const auto &c = str.at(i);
            const auto columns = advance(c.c, cell - x);
            if (!columns) {
                continue;
            }
            if (cell + columns > line.size()) {
                break;
            }
            if (c.c == '\t') {
                for (size_t t = 0; t < columns; ++t) {
                    line.at(cell + t) = FChar{' ', c.f};
                }
            }
            else {
                line.at(cell) = c;
                if (columns == 2) {
                    line.at(cell + 1) = FChar{' ', c.f};
                }
            }
            cell += columns;
        }
    }

    void title(std::string title) override {
        auto lock = std::unique_lock{_functionMutex};
        _functionList.push_back([this, title]() {
            _tv();
            _window.title(title.c_str());
        });
        triggerEventLoop();
    }

    std::string fontPath() {
        // JetBrains Mono (data/JetBrainsMono, SIL OFL 1.1), then the older
        // ones should it be missing
        {
            auto path = findFont("JetBrainsMono-Regular");
            if (!path.empty()) {
                return path.string();
            }
        }
        {
            auto path = findFont("SourceCodePro-Regular");
            if (!path.empty()) {
                return path.string();
            }
        }
        // Ubuntu Mono, if the system has it (it is not bundled)
        {
            auto path = findFont("UbuntuMono-Regular");
            if (!path.empty()) {
                return path.string();
            }
        }
        return findFont("UbuntuMono-R");
    }

    sdl::Dims resizePixels(int width,
                           int height,
                           bool shouldUpdateWindow = true) {
        auto dims = sdl::Dims{width / _screen->cache.charWidth,
                              height / _screen->cache.charHeight};

        resizeInternal(dims.w, dims.h, shouldUpdateWindow);

        pixelWidth = width;
        pixelHeight = height;

        return dims;
    }

    void resize(int width, int height) override {
        resizeInternal(width, height, true);
    }

    void resizeInternal(int width, int height, bool shouldUpdateWindow = true) {
        if (static_cast<size_t>(width) == this->_width &&
            static_cast<size_t>(height) == this->_height) {
            return;
        }

        if (width <= 0 || height <= 0) {
            throw std::runtime_error{"Invalid window size"};
        }

        lines.resize(height);

        for (auto &line : lines) {
            line.resize(width, ' ');
        }

        {
            auto l = std::lock_guard{refreshMutex};
            shownLines.resize(height);
            for (auto &line : shownLines) {
                line.resize(width, ' ');
            }
        }

        this->_width = width;
        this->_height = height;

        if (shouldUpdateWindow) {
            _window.size(width * _screen->cache.charWidth,
                         height * _screen->cache.charHeight);
            pixelWidth = width * _screen->cache.charWidth;
            pixelHeight = height * _screen->cache.charHeight;
        }

        _screen->resize(width, height);
    }

    void fontSize(int size) override {
        auto l = std::lock_guard{
            refreshMutex}; /// Make sure the lines is not currently being drawn
        _screen->resizeFont(size);
        pixelWidth = _screen->cache.charWidth * _width;
        pixelHeight = _screen->cache.charHeight * _height;
    }

    void fill(FChar color) {
        _tv();
        for (auto &line : lines) {
            for (auto &c : line) {
                c = color;
            }
        }
    }

    void renderLine(size_t y, FStringView str) {
        _tv();
        const auto width = static_cast<size_t>(_screen->canvas.width);
        for (size_t x = 0; x < str.size() && x < width; ++x) {
            auto c = str.at(x);

            if (!static_cast<uint32_t>(c.c)) {
                continue;
            }
            auto &s = _screen->canvas.at(x, y);

            // A wide character is drawn over its two cells.
            s.columns = charColumns(c.c) == 2 && x + 1 < width ? 2 : 1;
            s.glyph =
                _screen->cache.getCharacter(_renderer, std::string_view{c.c});

            auto style = [&]() -> Style & {
                if (static_cast<size_t>(c.f) < _styles.size()) {
                    return _styles.at(c.f);
                }
                return _styles.front();
            }();

            s.bg = style.bg;
            s.fg = style.fg;
        }
    }

    // Make sure that the bottom line aligns with the window border
    void drawBottomLine(sdl::RendererView renderer) {
        _tv();
        auto d = ProfileDuration{};
        _screen->render(
            renderer,
            0,
            pixelHeight - _screen->cache.charHeight,
            {0, _screen->canvas.height - 1, _screen->canvas.width, 1});
    }

    // Copy lines to be refreshed, may be called from the applications thread
    // and not the gui thread
    void copyLines() {
        auto l = std::lock_guard{
            refreshMutex}; /// Make sure the lines is not currently being drawn
        std::copy(lines.begin(), lines.end(), shownLines.begin());
        _shouldRefresh = true;
        auto event = SDL_Event{};
        event.type = SDL_USEREVENT;
        sdl::pushEvent(event);
    }

    // Update the _screen
    void updateScreen() {
        _tv();
        auto duration = ProfileDuration{};

        auto l = std::lock_guard{refreshMutex};
        _tv();
        {
            auto d = ProfileDuration{"Draw"};

            {
                auto d = ProfileDuration{"Render Lines"};
                for (size_t y = 0; y < shownLines.size(); ++y) {
                    renderLine(y, shownLines.at(y));
                }
            }

            // The text's background, also in the pixels past the last whole
            // cell at the window's right and bottom edges.
            _renderer.drawColor(_styles.size() > Palette::standard
                                    ? _styles.at(Palette::standard).bg
                                    : _styles.front().bg);
            _renderer.fillRect();

            auto rect = sdl::Rect{
                0, 0, _screen->canvas.width, _screen->canvas.height - 1};
            {
                auto d = ProfileDuration{"RenderScreen"};
                _screen->render(_renderer, 0, 0, rect);
            }
            drawBottomLine(_renderer);

            _renderer.drawColor(sdl::White);

            auto cellWidth = _screen->cache.charWidth;
            auto cellHeight = _screen->cache.charHeight;

            switch (_cursorStyle) {
            case CursorStyle::Beam:
                _renderer.fillRect(
                    sdl::Rect{static_cast<int>(cellWidth * _cursorPos.x()),
                              static_cast<int>(cellHeight * _cursorPos.y()),
                              1,
                              static_cast<int>(cellHeight)});
                break;
            case CursorStyle::Underline: {
                // vim's r: a line under the character, as thick as a beam
                // is wide, at least two pixels.
                const auto thickness =
                    std::max(2, static_cast<int>(cellHeight) / 8);
                _renderer.fillRect(sdl::Rect{
                    static_cast<int>(cellWidth * _cursorPos.x()),
                    static_cast<int>(cellHeight * (_cursorPos.y() + 1)) -
                        thickness,
                    static_cast<int>(cellWidth),
                    thickness});
                break;
            }
            case CursorStyle::Hidden:
                break;
            default:
                _screen->renderCursor(
                    _renderer, rect, _cursorPos.x(), _cursorPos.y());
                break;
            }
        }

        {
            auto d = ProfileDuration{"Present"};
            _renderer.present();
        }
    }

    size_t addStyle(const Color &fg, const Color &bg, size_t index) override {
        if (index == std::numeric_limits<size_t>::max()) {
            index = _styles.size();
        }
        if (index >= _styles.size()) {
            // At the index asked for, also when styles come out of order.
            _styles.resize(index + 1);
        }

        auto &style = _styles.at(index);

        style = {
            {fg.r(), fg.g(), fg.b(), 255},
            {bg.r(), bg.g(), bg.b(), 255},
        };

        return index;
    }

    void subscribe(IGuiScreen::CallbackT f) override {
        // auto lock = std::unique_lock{_createMutex};
        _callback = f;
    }

    void unsubscribe() override {
        _callback = {};
    }

    void loop() {
        _tv();
        for (; _isRunning;) {
            step(true);
        }
    }

    /// Input, functions to call and drawing, once. `wait`: for input first
    /// (on its own thread; not in a browser).
    void step(bool wait) {
        _tv();
        auto list = IScreen::EventListT{};

        if (auto e = getInput(wait); !std::holds_alternative<NullEvent>(e)) {
            list.push_back(std::move(e));
        }
        // All that is queued: some SDL events give no medit event (a letter's
        // key before its text), which does not mean the queue is empty.
        while (SDL_HasEvents(SDL_FIRSTEVENT, SDL_LASTEVENT)) {
            if (auto e = getInput(false);
                !std::holds_alternative<NullEvent>(e)) {
                list.push_back(std::move(e));
            }
        }
#ifdef __EMSCRIPTEN__
        // After the keys typed before it.
        if (auto text = browserPaste()) {
            list.push_back(PasteEvent{std::move(*text)});
        }
#endif

        if (!list.empty() && _callback) {
            _callback(std::move(list));
        }

        if (!_functionList.empty()) {
            auto lock = std::unique_lock{_functionMutex};
            for (auto &f : _functionList) {
                f();
            }
            _functionList.clear();
        }

        if (_shouldRefresh) {
            updateScreen(); // TODO: Only refresh when changes
            _shouldRefresh = false;
        }
    }

    void step() override {
        step(false);
    }

    Event getInput(bool wait) {
        _tv();
        auto e = [wait] {
            if (getOs() == Os::Emscripten) {
                return sdl::pollEvent();
            }
            else {
                if (wait) {
                    return sdl::waitEventTimeout(10000);
                }
                else {
                    return sdl::pollEvent();
                }
            }
        }();

        auto duration = ProfileDuration{};

        if (!e) {
            return NullEvent{};
        }

        auto sdlEvent = *e;

        switch (sdlEvent.type) {
        case SDL_QUIT:
            return {Key::Quit};
            break;
        case SDL_KEYDOWN: {
            auto keyEvent = keycodeToMeditKey(sdlEvent.key);

            if (keyEvent.key == Key::Unknown) {
                return NullEvent{};
            }

            auto mod = sdlEvent.key.keysym.mod;
            bool isAltgr = (mod & KMOD_RALT);

            if (mod & KMOD_CTRL) {
                auto sym = sdlEvent.key.keysym.sym;

                if (sym == 'v') {
#ifdef __EMSCRIPTEN__
                    // The browser's paste event brings the text (see
                    // browserPaste).
                    return NullEvent{};
#else
                    if (SDL_HasClipboardText()) {
                        return PasteEvent{SDL_GetClipboardText()};
                    }
                    return NullEvent{};
#endif
                }
            }

            if (isAltgr) {
                if (isNumericKey(sdlEvent.key.keysym.scancode)) {
                    // For some reason SDL2 outputs for example @ on a swedish
                    // keyboard and then also passes the non text key event.
                    // This just ignores the event that is not text
                    // Note: This is checked on linux, but not for windows where
                    // you could press ctrl+alt to have the same behaviour as
                    // altgr
                    return NullEvent{};
                }
            }

            keyEvent.modifiers = getModState(mod);

            // Alt+Enter (the fixes): as the browser gives it, not a new
            // line
            if (keyEvent.key == Key::Text && keyEvent.symbol == '\n' &&
                keyEvent.modifiers == Modifiers::Alt) {
                keyEvent = KeyEvent{Key::KeyCombination, '\n', Modifiers::Alt};
            }

            // Sometimes the alt-tab (switching windows) goes through to the
            // window. This is to ignore that event
            // This the logic needs to be more advanced than this though
            //            if (keyEvent.modifiers == Modifiers::Alt &&
            //                keyEvent.key == Key::Tab) {
            //                return NullEvent{};
            //            }

            // Shift+F8 (the previous annotation).
            if (keyEvent.key == Key::F8 && (mod & KMOD_SHIFT)) {
                keyEvent.modifiers = static_cast<Modifiers>(
                    static_cast<int>(keyEvent.modifiers) |
                    static_cast<int>(Modifiers::Shift));
            }
            // Shift+Tab (indents back a selection).
            if (keyEvent.key == Key::Tab &&
                keyEvent.modifiers == Modifiers::None && (mod & KMOD_SHIFT)) {
                keyEvent.modifiers = Modifiers::Shift;
            }
            // Ctrl+Shift+Tab: the one shortcut with Shift (the previous
            // buffer); elsewhere Shift is in the text itself.
            if (keyEvent.key == Key::Tab &&
                keyEvent.modifiers == Modifiers::Ctrl && (mod & KMOD_SHIFT)) {
                keyEvent.modifiers =
                    static_cast<Modifiers>(static_cast<int>(Modifiers::Ctrl) |
                                           static_cast<int>(Modifiers::Shift));
            }

            if (keyEvent.modifiers != Modifiers::None &&
                (keyEvent.key == Key::Space || keyEvent.symbol == "\n" ||
                 keyEvent.key == Key::Tab || keyEvent.key == Key::Backspace)) {

                if (keyEvent.key == Key::Backspace) {
                    keyEvent.symbol = '\b';
                }

                keyEvent.key = Key::KeyCombination;
            }

            // This is to prevent text input to be registered twice (as text and
            // as keydown)
            if (keyEvent.key == Key::KeyCombination &&
                keyEvent.modifiers == Modifiers::None) {
                return NullEvent{};
            }

            return keyEvent;

            break;
        }

        case SDL_TEXTINPUT: {
            auto text = sdlEvent.text;

            auto ch = Utf8Char{&text.text[0]};

            // For some reason the modifiers is not part of the text event
            auto mod = SDL_GetModState();

            if (mod & KMOD_CTRL) {
                if (ch == '+') {
                    enlargeText();
                    return NullEvent{};
                }
                else if (ch == '-') {
                    shrinkText();
                    return NullEvent{};
                }
            }

            if (shouldIgnoreTextInput(ch[0])) {
                return NullEvent{};
            }

            return KeyEvent{Key::Text, ch};
        } break;

        case SDL_WINDOWEVENT:
            switch (sdlEvent.window.event) {
            case SDL_WINDOWEVENT_RESIZED: {
                resizePixels(
                    sdlEvent.window.data1, sdlEvent.window.data2, false);
                auto r = ResizeEvent{};
                r.width = _width;
                r.height = _height;
                return r;
                break;
            }
            default:
                return NullEvent{};
                break;
            }
            break;

        case SDL_MOUSEWHEEL: {
            // Where the mouse is: the wheel scrolls what is under it.
            int mouseX = 0;
            int mouseY = 0;
            SDL_GetMouseState(&mouseX, &mouseY);
            if (sdlEvent.wheel.y != 0) {
                return MouseWheelEvent{mouseX / _screen->cache.charWidth,
                                       mouseY / _screen->cache.charHeight,
                                       sdlEvent.wheel.y};
            }
            break;
        }

        case SDL_MOUSEBUTTONDOWN:
            return MouseDownEvent{1,
                                  sdlEvent.button.x / _screen->cache.charWidth,
                                  sdlEvent.button.y /
                                      _screen->cache.charHeight};

            break;

        case SDL_MOUSEBUTTONUP:
            return MouseUpEvent{1,
                                sdlEvent.button.x / _screen->cache.charWidth,
                                sdlEvent.button.y / _screen->cache.charHeight};

        case SDL_MOUSEMOTION:
            // Only drags: moves with the left button held.
            if (sdlEvent.motion.state & SDL_BUTTON_LMASK) {
                return MouseMoveEvent{
                    1,
                    sdlEvent.motion.x / _screen->cache.charWidth,
                    sdlEvent.motion.y / _screen->cache.charHeight};
            }
            break;
        }

        return NullEvent{};
    }

    void simulateWindowResizeEvent() {
        auto size = _window.size();

        auto event = sdl::Event{};
        event.type = SDL_WINDOWEVENT;
        event.window.event = SDL_WINDOWEVENT_RESIZED;
        event.window.windowID = SDL_GetWindowID(_window);
        event.window.data1 = size.w;
        event.window.data2 = size.h;
        sdl::pushEvent(event);
        refresh();
    }

    void triggerEventLoop() {
        auto event = sdl::Event{};

        event.type = SDL_USEREVENT + 0;

        sdl::pushEvent(event);
    }

    void enlargeText() {
        fontSize(_screen->fontSize() + 2);
        auto size = _window.size();
        resizePixels(size.w, size.h, false);
        simulateWindowResizeEvent();
    }

    void shrinkText() {
        auto oldSize = _screen->fontSize();
        if (oldSize <= 4) {
            return;
        }
        fontSize(_screen->fontSize() - 2);
        auto size = _window.size();
        resizePixels(size.w, size.h, false);
        simulateWindowResizeEvent();
    }

    sdl::Surface readPixels() override {
        using namespace std::chrono_literals;
        while (_shouldRefresh) {
            std::this_thread::sleep_for(1ms);
        }
        auto l = std::lock_guard{refreshMutex};
        auto surface = sdl::Surface::create(0,
                                            pixelWidth,
                                            pixelHeight,
                                            32,
                                            0x00FF0000,
                                            0x0000FF00,
                                            0x000000FF,
                                            0xFF000000);

        if (_renderer.readPixels(sdl::SurfaceView{surface})) {
            return nullptr;
        }

        return surface;
    }

    std::string clipboardData() override {
        return SDL_GetClipboardText();
    }

    void clipboardData(std::string text) override {
        SDL_SetClipboardText(text.data());
#ifdef __EMSCRIPTEN__
        // Also the system's, where the browser allows it (https, a key or a
        // click just before).
        // clang-format off
        EM_ASM({
            if (navigator.clipboard) {
                navigator.clipboard.writeText(UTF8ToString($0))
                    .catch(function() {});
            }
        }, text.c_str());
        // clang-format on
#endif
    }

    void clear() override {
        fill({});
    }

    void cursor(size_t x, size_t y) override {
        _cursorPos.x(x);
        _cursorPos.y(y);
    }

    size_t width() const override {
        return static_cast<size_t>(_width);
    }

    size_t height() const override {
        return static_cast<size_t>(_height);
    }

    void cursorStyle(CursorStyle style) override {
        _cursorStyle = style;
    }

    void palette(const Palette &palette) override {
        _palette = palette;
    }

    void refresh() override {
        auto duration = ProfileDuration{};
        if (_palette.isChanged()) {
            _palette.update(*this);
        }
        copyLines();
    }
};

std::unique_ptr<IGuiScreen> createGuiScreen() {
    return std::make_unique<GuiScreen>(85, 40, 14);
}
