#ifdef __EMSCRIPTEN__

#include "screen/canvasscreen.h"
#include "screen/browserkeys.h"
#include "screen/iframescreen.h"
#include "syntax/color.h"
#include "syntax/palette.h"
#include "text/displaycolumns.h"
#include "text/fstring.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/val.h>
#include <optional>
#include <string>
#include <vector>

using emscripten::val;

namespace {

/// The fonts asked for, the first the system has: monospace fonts common on
/// each system, then the browser's own.
constexpr auto fontFamilies =
    R"("JetBrains Mono", ui-monospace, "SF Mono", Menlo, Consolas, )"
    R"("DejaVu Sans Mono", )"
    R"("Liberation Mono", "Ubuntu Mono", monospace)";

/// The id of the hidden text field that takes the keyboard's text.
/// The first screen's text field; web/shell.html focuses it. Others get
/// "medit-input-2" and so on.
constexpr auto inputId = "medit-input";

std::string cssColor(const Color &color) {
    char text[8] = {};
    std::snprintf(text,
                  sizeof(text),
                  "#%02x%02x%02x",
                  static_cast<unsigned>(color.r()),
                  static_cast<unsigned>(color.g()),
                  static_cast<unsigned>(color.b()));
    return text;
}

/// The same characters in the same formats (FString's == compares only the
/// characters: a row that only changes colour, as when highlighting comes,
/// must be drawn again).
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

/// UTF-8 characters, one by one.
std::vector<Utf8Char> characters(const std::string &text) {
    auto ret = std::vector<Utf8Char>{};
    for (size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i]);
        const auto size = first < 0x80   ? 1u
                          : first < 0xE0 ? 2u
                          : first < 0xF0 ? 3u
                                         : 4u;
        ret.emplace_back(std::string_view{text}.substr(i, size));
        i += size;
    }
    return ret;
}

class CanvasScreen;

/// Every canvas screen on the page: what the document and the window tell
/// (a button let go anywhere, a new window size) goes to each.
std::vector<CanvasScreen *> &screens() {
    static auto screens = std::vector<CanvasScreen *>{};
    return screens;
}

class CanvasScreen : public IScreen, public IFrameScreen {
public:
    explicit CanvasScreen(val canvas)
        : _canvas{std::move(canvas)}
        , _context{_canvas.call<val>("getContext", std::string{"2d"})}
        , _number{++_made} {
        // An id to find it by: the events below are registered on selectors
        if (_canvas["id"].as<std::string>().empty()) {
            _canvas.set("id", "medit-canvas-" + std::to_string(_number));
        }
        _canvasSelector = "#" + _canvas["id"].as<std::string>();
        createInput();
        showRenderer();
        _styles.resize(16);
        listen();
        fit();
    }

    ~CanvasScreen() override {
        // Only this screen's: other screens on the page go on.
        const auto input = "#" + _inputId;
        emscripten_set_keydown_callback(input.c_str(), nullptr, true, nullptr);
        for (auto *set : {emscripten_set_mousedown_callback_on_thread,
                          emscripten_set_mousemove_callback_on_thread}) {
            set(_canvasSelector.c_str(),
                nullptr,
                true,
                nullptr,
                EM_CALLBACK_THREAD_CONTEXT_CALLING_THREAD);
        }
        emscripten_set_wheel_callback(
            _canvasSelector.c_str(), nullptr, true, nullptr);
        for (auto *set : {emscripten_set_touchstart_callback_on_thread,
                          emscripten_set_touchmove_callback_on_thread,
                          emscripten_set_touchend_callback_on_thread,
                          emscripten_set_touchcancel_callback_on_thread}) {
            set(_canvasSelector.c_str(),
                nullptr,
                true,
                nullptr,
                EM_CALLBACK_THREAD_CONTEXT_CALLING_THREAD);
        }
        if (auto observer = _canvas["meditObserver"]; !observer.isUndefined()) {
            observer.call<void>("disconnect");
        }
        std::erase(screens(), this);
        if (screens().empty()) {
            emscripten_set_mouseup_callback(
                EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr, true, nullptr);
            emscripten_set_resize_callback(
                EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, false, nullptr);
        }
        _input.call<void>("remove");
    }

    // @see IScreen
    void draw(size_t x, size_t y, FStringView str) override {
        if (y >= _lines.size()) {
            return;
        }
        // One cell per column, as the GUI: a wide character takes two, the
        // second blank in its style; combining marks take none.
        auto &line = _lines.at(y);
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

    void refresh() override {
        if (_palette.isChanged()) {
            _palette.update(*this);
            _shownValid = false;
        }
        _shouldDraw = true;
    }

    void clear() override {
        for (auto &line : _lines) {
            std::fill(line.begin(), line.end(), FChar{' ', 0});
        }
    }

    void cursor(size_t x, size_t y) override {
        _cursorX = x;
        _cursorY = y;
    }

    void title(std::string title) override {
        val::global("document").set("title", title);
    }

    void palette(const Palette &palette) override {
        _palette = palette;
    }

    std::string clipboardData() override {
        return _clipboard;
    }

    void clipboardData(std::string text) override {
        _clipboard = text;
        // The system's too, where the browser allows it.
        auto clipboard = val::global("navigator")["clipboard"];
        if (!clipboard.isUndefined()) {
            clipboard.call<val>("writeText", text);
        }
    }

    size_t addStyle(const Color &foreground,
                    const Color &background,
                    size_t index) override {
        if (index == std::numeric_limits<size_t>::max()) {
            index = _styles.size();
        }
        if (index >= _styles.size()) {
            _styles.resize(index + 1);
        }
        _styles.at(index) = {cssColor(foreground), cssColor(background)};
        _shownValid = false;
        return index;
    }

    void cursorStyle(CursorStyle style) override {
        _cursorStyle = style;
    }

    void subscribe(CallbackT f) override {
        _callback = std::move(f);
    }

    void unsubscribe() override {
        _callback = {};
    }

    // @see IFrameScreen
    std::vector<std::string> rows() const override {
        auto ret = std::vector<std::string>{};
        for (auto &line : _lines) {
            ret.push_back(std::string{line});
        }
        return ret;
    }

    // @see IFrameScreen
    void step() override {
        if (_canvas["meditResized"].isTrue()) {
            _canvas.set("meditResized", false);
            _shouldFit = true;
        }
        if (_shouldFit) {
            fit();
        }
        readText();
        if (!_events.empty() && _callback) {
            _callback(std::exchange(_events, {}));
        }
        if (_shouldDraw) {
            _shouldDraw = false;
            render();
        }
    }

private:
    struct Style {
        std::string fg = "#ffffff";
        std::string bg = "#000000";
    };

    // ---- Input -----------------------------------------------------------

    /// The hidden text field that has the keyboard: typed text, IME and
    /// phone keyboards arrive in it.
    void createInput() {
        auto document = val::global("document");
        _input = document.call<val>("createElement", std::string{"textarea"});
        _inputId = _number == 1
                       ? std::string{inputId}
                       : std::string{inputId} + "-" + std::to_string(_number);
        _input.set("id", _inputId);
        // For the page to find (medit-embed.js's focus())
        _canvas["dataset"].set("meditInput", _inputId);
        _input.call<void>(
            "setAttribute", std::string{"aria-label"}, std::string{"medit"});
        _input.set("spellcheck", false);
        _input.call<void>(
            "setAttribute", std::string{"autocapitalize"}, std::string{"off"});
        _input.call<void>(
            "setAttribute", std::string{"autocomplete"}, std::string{"off"});
        _input["style"].set(
            "cssText",
            std::string{"position: fixed; left: 0; top: 0; width: 1px; "
                        "height: 1px; opacity: 0; border: 0; padding: 0; "
                        "resize: none; overflow: hidden;"});
        document["body"].call<void>("appendChild", _input);
        // Pasted text and an IME composing a character, kept on this field
        // (read in readText): each screen its own.
        EM_ASM(
            {
                const input = document.getElementById(UTF8ToString($0));
                input.addEventListener(
                    'paste', function(event) {
                        input.meditPaste =
                            event.clipboardData.getData('text/plain');
                        event.preventDefault();
                        event.stopPropagation();
                    });
                input.addEventListener(
                    'compositionstart',
                    function() { input.meditComposing = true; });
                input.addEventListener(
                    'compositionend',
                    function() { input.meditComposing = false; });
            },
            _inputId.c_str());
        focus();
    }

    void focus() {
        _input.call<void>("focus");
    }

    /// Says on the page (web/shell.html's caption) that this screen is the
    /// one drawing: it has started.
    void showRenderer() {
        auto note = val::global("document")
                        .call<val>("getElementById", std::string{"renderer"});
        if (!note.isNull()) {
            note.set("textContent",
                     std::string{"\u00b7 drawn with the canvas renderer"});
        }
        val::global("console").call<void>(
            "log", std::string{"medit: the canvas renderer is drawing"});
    }

    void listen() {
        // The canvas' own size: a page may resize it (a pane beside it
        // grows) without the window changing. Read in step().
        // (JavaScript: clang-format would make !== into != =)
        // clang-format off
        EM_ASM(
            {
                const canvas = document.querySelector(UTF8ToString($0));
                if (canvas && typeof ResizeObserver !== 'undefined') {
                    canvas.meditObserver = new ResizeObserver(
                        function() { canvas.meditResized = true; });
                    canvas.meditObserver.observe(canvas);
                }
            },
            _canvasSelector.c_str());
        // clang-format on
        const auto input = "#" + _inputId;
        const auto *canvas = _canvasSelector.c_str();
        emscripten_set_keydown_callback(input.c_str(), this, true, onKey);
        emscripten_set_mousedown_callback(canvas, this, true, onMouseDown);
        emscripten_set_mousemove_callback(canvas, this, true, onMouseMove);
        emscripten_set_wheel_callback(canvas, this, true, onWheel);
        // A finger: dragging scrolls, a tap clicks
        emscripten_set_touchstart_callback(canvas, this, true, onTouchStart);
        emscripten_set_touchmove_callback(canvas, this, true, onTouchMove);
        emscripten_set_touchend_callback(canvas, this, true, onTouchEnd);
        emscripten_set_touchcancel_callback(canvas, this, true, onTouchCancel);
        // The document's and the window's: once, for every screen
        if (screens().empty()) {
            emscripten_set_mouseup_callback(
                EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr, true, onMouseUp);
            emscripten_set_resize_callback(
                EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, false, onResize);
        }
        screens().push_back(this);
    }

    static EM_BOOL onKey(int, const EmscriptenKeyboardEvent *e, void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        const auto key = std::string_view{e->key};
        // Ctrl+V: the browser pastes, its paste event brings the text.
        if ((e->ctrlKey || e->metaKey) && !e->altKey &&
            (key == "v" || key == "V")) {
            return false;
        }
        auto event = browserKey(key, e->ctrlKey, e->altKey, e->shiftKey);
        if (!event) {
            return false; // Text: into the text field, read in step().
        }
        // Ctrl with + and - change the text's size, as in the GUI.
        if (event->key == Key::KeyCombination &&
            event->modifiers == Modifiers::Ctrl &&
            (event->symbol == '+' || event->symbol == '=' ||
             event->symbol == '-')) {
            self.fontSize(self._fontSize + (event->symbol == '-' ? -2 : 2));
            return true;
        }
        self._events.push_back(*event);
        return true; // Not also to the browser (Ctrl+F, Tab, F5...).
    }

    /// The cell under a mouse event, from where the canvas is on the page
    /// (the event may be the document's: a button let go elsewhere).
    std::pair<int, int> cellAt(const EmscriptenMouseEvent &e) const {
        return cellAt(e.clientX, e.clientY);
    }

    /// The cell under a point in the page's (CSS) pixels
    std::pair<int, int> cellAt(double clientX, double clientY) const {
        auto box = _canvas.call<val>("getBoundingClientRect");
        const auto x = clientX - box["left"].as<double>();
        const auto y = clientY - box["top"].as<double>();
        return {static_cast<int>(std::floor(x * _ratio / _cellWidth)),
                static_cast<int>(std::floor(y * _ratio / _cellHeight))};
    }

    /// One finger down: a drag scrolls (the text follows the finger, a line
    /// a cell's height), a tap without moving clicks there. Two fingers are
    /// the browser's (zooming).
    static EM_BOOL onTouchStart(int,
                                const EmscriptenTouchEvent *e,
                                void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        if (e->numTouches != 1) {
            self._touching = false;
            return false;
        }
        self._touching = true;
        self._touchMoved = false;
        self._touchStartX = e->touches[0].clientX;
        self._touchStartY = e->touches[0].clientY;
        self._touchLastY = e->touches[0].clientY;
        self._touchPixels = 0;
        return true; // No mouse events made from it, no page scrolling
    }

    static EM_BOOL onTouchMove(int, const EmscriptenTouchEvent *e, void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        if (!self._touching || e->numTouches != 1) {
            return false;
        }
        const auto &touch = e->touches[0];
        // A few pixels is still a tap
        constexpr auto slop = 6;
        if (std::abs(touch.clientX - self._touchStartX) > slop ||
            std::abs(touch.clientY - self._touchStartY) > slop) {
            self._touchMoved = true;
        }
        if (!self._touchMoved) {
            return true;
        }
        // The finger up is as the wheel down: the text moves with it
        self._touchPixels += self._touchLastY - touch.clientY;
        self._touchLastY = touch.clientY;
        const auto lineHeight = self._cellHeight / self._ratio;
        const auto lines = std::trunc(self._touchPixels / lineHeight);
        if (lines != 0) {
            self._touchPixels -= lines * lineHeight;
            auto [x, y] = self.cellAt(touch.clientX, touch.clientY);
            // Exactly these lines, not steps of wheel_lines; a popup's list
            // moves a row a line
            self._events.push_back(MouseWheelEvent{
                .x = x,
                .y = y,
                .steps = -static_cast<int>(lines),
                .lines = -static_cast<int>(lines),
            });
        }
        return true;
    }

    static EM_BOOL onTouchEnd(int, const EmscriptenTouchEvent *e, void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        if (!self._touching) {
            return false;
        }
        self._touching = false;
        if (self._touchMoved) {
            return true;
        }
        // A tap: a click where it began, and the keyboard (the text field)
        self.focus();
        auto [x, y] = self.cellAt(self._touchStartX, self._touchStartY);
        self._events.push_back(MouseDownEvent{1, x, y});
        self._events.push_back(MouseUpEvent{1, x, y});
        return true;
    }

    static EM_BOOL onTouchCancel(int,
                                 const EmscriptenTouchEvent *,
                                 void *data) {
        static_cast<CanvasScreen *>(data)->_touching = false;
        return false;
    }

    static EM_BOOL onMouseDown(int, const EmscriptenMouseEvent *e, void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        self.focus(); // The keys to the editor again.
        if (e->button != 0) {
            return false;
        }
        auto [x, y] = self.cellAt(*e);
        self._events.push_back(MouseDownEvent{1, x, y});
        self._buttonDown = true;
        return true;
    }

    static EM_BOOL onMouseMove(int, const EmscriptenMouseEvent *e, void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        if (!self._buttonDown || !(e->buttons & 1)) {
            return false; // Only drags.
        }
        auto [x, y] = self.cellAt(*e);
        self._events.push_back(MouseMoveEvent{1, x, y});
        return true;
    }

    /// The document's: to the screen whose canvas the button went down on
    static EM_BOOL onMouseUp(int, const EmscriptenMouseEvent *e, void *) {
        for (auto *self : screens()) {
            if (!self->_buttonDown) {
                continue;
            }
            self->_buttonDown = false;
            auto [x, y] = self->cellAt(*e);
            self->_events.push_back(MouseUpEvent{1, x, y});
        }
        return false;
    }

    static EM_BOOL onWheel(int, const EmscriptenWheelEvent *e, void *data) {
        auto &self = *static_cast<CanvasScreen *>(data);
        // Lines, or pixels gathered to lines; up is positive, as with SDL.
        auto lines = e->deltaY;
        if (e->deltaMode == DOM_DELTA_PIXEL) {
            self._wheelPixels += e->deltaY;
            lines = std::trunc(self._wheelPixels / 40);
            self._wheelPixels -= lines * 40;
        }
        else if (e->deltaMode == DOM_DELTA_PAGE) {
            lines *= 10;
        }
        if (lines != 0) {
            auto [x, y] = self.cellAt(e->mouse);
            self._events.push_back(
                MouseWheelEvent{x, y, -static_cast<int>(lines)});
        }
        return true;
    }

    static EM_BOOL onResize(int, const EmscriptenUiEvent *, void *) {
        for (auto *self : screens()) {
            self->_shouldFit = true;
        }
        return false;
    }

    /// What was typed into the text field since the last frame, and text
    /// pasted (web/shell.html keeps it from the paste event). Not while an
    /// IME is composing a character.
    void readText() {
        auto pasted = _input["meditPaste"];
        if (!pasted.isUndefined() && !pasted.isNull()) {
            _events.push_back(PasteEvent{pasted.as<std::string>()});
            _input.set("meditPaste", val::null());
        }
        if (_input["meditComposing"].isTrue()) {
            return;
        }
        const auto text = _input["value"].as<std::string>();
        if (text.empty()) {
            return;
        }
        _input.set("value", std::string{});
        for (auto &c : characters(text)) {
            if (c == '\n' || c == '\r') {
                continue; // Enter comes as a key.
            }
            _events.push_back(KeyEvent{Key::Text, c});
        }
    }

    // ---- Size --------------------------------------------------------------

    /// The canvas' pixels as many as it takes on the page, and the cells in
    /// it; medit is told the new size.
    void fit() {
        _shouldFit = false;
        _ratio = std::max(
            val::global("window")["devicePixelRatio"].as<double>(), 1.0);
        const auto cssWidth = _canvas["clientWidth"].as<double>();
        const auto cssHeight = _canvas["clientHeight"].as<double>();
        _canvas.set("width", static_cast<int>(std::round(cssWidth * _ratio)));
        _canvas.set("height", static_cast<int>(std::round(cssHeight * _ratio)));
        measureFont(); // Setting the size resets the context.

        const auto width = std::max(
            static_cast<size_t>(cssWidth * _ratio / _cellWidth), size_t{1});
        const auto height = std::max(
            static_cast<size_t>(cssHeight * _ratio / _cellHeight), size_t{1});
        // Drawn again in any case (the canvas was cleared). The rows are
        // kept when the size in cells is the same: the editor sends only rows
        // that change (BufferedScreen), so it sends none then.
        if (_lines.size() != height || _lines.empty() ||
            _lines.front().size() != width) {
            _lines.assign(height, FString{width, FChar{' ', 0}});
        }
        _shownValid = false;
        _shouldDraw = true;
        _events.push_back(ResizeEvent{width, height});
    }

    void fontSize(int size) {
        _fontSize = std::clamp(size, 6, 48);
        _shouldFit = true;
    }

    void measureFont() {
        const auto pixels = std::round(_fontSize * _ratio);
        _font = std::to_string(static_cast<int>(pixels)) + "px " + fontFamilies;
        _context.set("font", _font);
        _context.set("textBaseline", std::string{"alphabetic"});
        // The width: the font's advance (monospaced). The height: as tall as
        // the font's │, so that its box-drawing characters meet from row to
        // row; the baseline where that puts the glyphs.
        auto wide =
            _context.call<val>("measureText", std::string{"MMMMMMMMMM"});
        const auto advance = wide["width"].as<double>() / 10;
        // Whole pixels a cell, and the letters spaced to it: every
        // character of a run lands on its cell, as in a terminal.
        _cellWidth = std::max(1.0, std::round(advance));
        _context.set("letterSpacing",
                     std::to_string(_cellWidth - advance) + "px");
        // The height: the font's own ascent and descent, as a terminal (and
        // SDL) has them, and below the baseline as far as _, j and g reach
        // (in some fonts _ goes a pixel below the font's descent). Whole
        // pixels, rounded up: every glyph stays in its own row, so a row
        // drawn again never covers part of its neighbour's _ or j. (│ is a
        // pixel taller than the font's ascent; it still covers its own
        // cell, so lines meet whichever rows were drawn last.)
        auto metrics = _context.call<val>("measureText", std::string{"M"});
        auto fontAscent = metrics["fontBoundingBoxAscent"];
        auto fontDescent = metrics["fontBoundingBoxDescent"];
        if (fontAscent.isUndefined() || fontDescent.isUndefined()) {
            _ascent = std::round(pixels * 0.8);
            _cellHeight = std::ceil(pixels * 1.2);
            return;
        }
        auto descent = fontDescent.as<double>();
        for (auto glyph : {"_", "j", "g"}) {
            auto box = _context.call<val>("measureText", std::string{glyph});
            descent =
                std::max(descent, box["actualBoundingBoxDescent"].as<double>());
        }
        _ascent = std::ceil(fontAscent.as<double>());
        _cellHeight = _ascent + std::ceil(descent);
    }

    // ---- Drawing -----------------------------------------------------------

    const Style &style(FormatType f) const {
        const auto index = static_cast<size_t>(f);
        return index < _styles.size() ? _styles.at(index) : _styles.front();
    }

    double left(size_t x) const {
        return std::round(static_cast<double>(x) * _cellWidth);
    }

    double top(size_t y) const {
        return static_cast<double>(y) * _cellHeight;
    }

    /// The rows that changed since the last frame, and the cursor.
    void render() {
        if (!_shownValid || _shown.size() != _lines.size()) {
            _shown.assign(_lines.size(), FString{});
            _shownValid = true;
            // Everything is drawn again: first the text's background over
            // the whole canvas, also the pixels past the last whole cell at
            // its right and bottom edges.
            fillRect(style(Palette::standard).bg,
                     0,
                     0,
                     _canvas["width"].as<double>(),
                     _canvas["height"].as<double>());
        }
        // The rows the cursor was and is on: drawn again around it.
        const auto cursorMoved = _cursorX != _shownCursorX ||
                                 _cursorY != _shownCursorY ||
                                 _cursorStyle != _shownCursorStyle;
        // All the backgrounds first, then all the text: a glyph that
        // reaches into the next row (│ is a pixel taller than a cell) is not
        // painted over by that row's background.
        auto changed = std::vector<size_t>{};
        for (size_t y = 0; y < _lines.size(); ++y) {
            const auto touchesCursor =
                cursorMoved && (y == _cursorY || y == _shownCursorY);
            if (!sameCells(_lines[y], _shown[y]) || touchesCursor) {
                changed.push_back(y);
            }
        }
        for (auto y : changed) {
            renderBackground(y, _lines[y]);
        }
        for (auto y : changed) {
            renderText(y, _lines[y]);
            _shown[y] = _lines[y];
            if (y == _cursorY) {
                renderCursor();
            }
        }
        _shownCursorX = _cursorX;
        _shownCursorY = _cursorY;
        _shownCursorStyle = _cursorStyle;
    }

    void fillRect(
        const std::string &color, double x, double y, double w, double h) {
        _context.set("fillStyle", color);
        _context.call<void>("fillRect", x, y, w, h);
    }

    void fillText(const std::string &color,
                  const std::string &text,
                  double x,
                  double y,
                  std::optional<double> maxWidth = {}) {
        _context.set("fillStyle", color);
        if (maxWidth) {
            _context.call<void>("fillText", text, x, y, *maxWidth);
        }
        else {
            _context.call<void>("fillText", text, x, y);
        }
    }

    void renderBackground(size_t y, const FString &line) {
        const auto rowTop = top(y);
        // A run of one style at a time.
        for (size_t x = 0; x < line.size();) {
            auto end = x + 1;
            const auto &bg = style(line.at(x).f).bg;
            while (end < line.size() && style(line.at(end).f).bg == bg) {
                ++end;
            }
            fillRect(bg, left(x), rowTop, left(end) - left(x), _cellHeight);
            x = end;
        }
    }

    void renderText(size_t y, const FString &line) {
        const auto baseline = top(y) + _ascent;
        // Text: runs of one-column characters in one style, as one string
        // that the (monospaced) font lays out itself, so that ─ and the
        // like meet; at most as wide as their cells, should a character come
        // from a wider fallback font. Wide characters each over two cells.
        for (size_t x = 0; x < line.size();) {
            const auto &c = line.at(x).c;
            if (c == ' ' || codePoint(c) == 0) {
                ++x; // Blank, or a cell nothing was drawn in
                continue;
            }
            const auto &fg = style(line.at(x).f).fg;
            if (charColumns(c) != 2) {
                auto text = std::string{};
                auto end = x;
                while (end < line.size() && charColumns(line.at(end).c) != 2 &&
                       line.at(end).c != ' ' &&
                       codePoint(line.at(end).c) != 0 &&
                       style(line.at(end).f).fg == fg) {
                    text += line.at(end).c.toString();
                    ++end;
                }
                // The limit a pixel wide of the cells: rounding alone must
                // not squeeze the run.
                fillText(fg, text, left(x), baseline, left(end) - left(x) + 1);
                x = end;
                continue;
            }
            fillText(
                fg, c.toString(), left(x), baseline, left(x + 2) - left(x));
            x += 2;
        }
    }

    void renderCursor() {
        if (_cursorY >= _lines.size() || _cursorX >= _lines[_cursorY].size() ||
            _cursorStyle == CursorStyle::Hidden) {
            return;
        }
        const auto &cell = _lines[_cursorY].at(_cursorX);
        const auto &look = style(cell.f);
        const auto x = left(_cursorX);
        const auto y = top(_cursorY);
        const auto width = left(_cursorX + 1) - x;
        switch (_cursorStyle) {
        case CursorStyle::Beam:
            fillRect(
                look.fg, x, y, std::max(1.0, std::round(_ratio)), _cellHeight);
            break;
        case CursorStyle::Underline: {
            const auto thickness = std::max(2.0, std::round(_cellHeight / 8));
            fillRect(look.fg, x, y + _cellHeight - thickness, width, thickness);
            break;
        }
        default: {
            // Block: the character in the background's colour on its text's.
            fillRect(look.fg, x, y, width, _cellHeight);
            if (cell.c != ' ') {
                fillText(look.bg, cell.c.toString(), x, y + _ascent, width);
            }
            break;
        }
        }
    }

    val _canvas;
    val _context;
    val _input = val::undefined();

    int _fontSize = 14;
    std::string _font;
    double _ratio = 1;
    double _cellWidth = 8;
    double _cellHeight = 16;
    double _ascent = 12;

    std::vector<FString> _lines;
    std::vector<FString> _shown;
    bool _shownValid = false;
    bool _shouldDraw = true;
    bool _shouldFit = false;

    size_t _cursorX = 0;
    size_t _cursorY = 0;
    size_t _shownCursorX = 0;
    size_t _shownCursorY = 0;
    CursorStyle _cursorStyle = CursorStyle::Block;
    CursorStyle _shownCursorStyle = CursorStyle::Block;

    std::vector<Style> _styles;
    Palette _palette;
    std::string _clipboard;

    CallbackT _callback;
    EventListT _events;
    bool _buttonDown = false;

    static inline int _made = 0; ///< Screens made, for their ids
    int _number = 0;
    std::string _canvasSelector; ///< "#medit-canvas-2"
    std::string _inputId;
    double _wheelPixels = 0;
    /// One finger on the canvas (onTouchStart)
    bool _touching = false;
    bool _touchMoved = false;
    int _touchStartX = 0;
    int _touchStartY = 0;
    int _touchLastY = 0;
    double _touchPixels = 0;
};

} // namespace

std::unique_ptr<IScreen> createCanvasScreen() {
    return createCanvasScreen(val::global("Module")["canvas"]);
}

std::unique_ptr<IScreen> createCanvasScreen(emscripten::val canvas) {
    return std::make_unique<CanvasScreen>(std::move(canvas));
}

#endif
