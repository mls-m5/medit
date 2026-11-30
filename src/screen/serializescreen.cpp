#include "serializescreen.h"
#include "core/inarchive.h"
#include "core/outarchive.h"
#include "core/profiler.h"
#include "syntax/palette.h"
#include <sstream>
#include <string_view>

using namespace std::literals;

SerializeScreen::SerializeScreen(std::shared_ptr<IConnection> connection)
    : _connection{connection} {
    connection->subscribe([this](std::string_view str) { receive(str); });
}

SerializeScreen::~SerializeScreen() {
    _connection->close();
}

void SerializeScreen::draw(size_t x, size_t y, FStringView str) {
    PROFILE_FUNCTION();
    _frame.rows.emplace_back(x, y, str);
}

void SerializeScreen::refresh() {
    PROFILE_FUNCTION();
    auto cursor = std::pair{_frame.cursorX, _frame.cursorY};
    if (!_frame.clear && _frame.rows.empty() && !_frame.title &&
        !_frame.cursorStyle && _cursor == cursor) {
        return; // The client already shows this
    }
    _cursor = cursor;
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", "frame"s);
        arch("value", _frame);
    }
    _frame = {.cursorX = cursor.first, .cursorY = cursor.second};
    send(std::string_view{ss.str()});
}

void SerializeScreen::clear() {
    PROFILE_FUNCTION();
    _frame.clear = true;
    _frame.rows.clear();
}

void SerializeScreen::cursor(size_t x, size_t y) {
    _frame.cursorX = x;
    _frame.cursorY = y;
}

void SerializeScreen::title(std::string title) {
    if (title == _title) {
        _frame.title.reset();
        return;
    }
    _title = title;
    _frame.title = std::move(title);
}

void SerializeScreen::palette(const Palette &palette) {
    PROFILE_FUNCTION();
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", "palette"s);
        arch.set("value", palette);
    }
    send(std::string_view{ss.str()});
}

size_t SerializeScreen::addStyle(const Color &foreground,
                                 const Color &background,
                                 size_t index) {
    PROFILE_FUNCTION();
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", "add_style"s);
        auto c = foreground;
        arch("foreground", c);
        c = background;
        arch("background", c);
        arch("index", index);
    }
    send(std::string_view{ss.str()});
    // TODO: Implement this
    return 0;
}

void SerializeScreen::cursorStyle(CursorStyle style) {
    if (style == _cursorStyle) {
        _frame.cursorStyle.reset();
        return;
    }
    _cursorStyle = style;
    _frame.cursorStyle = style;
}

void SerializeScreen::subscribe(CallbackT f) {
    auto pending = std::vector<Event>{};
    {
        auto lock = std::unique_lock(_mutex);
        _callback = f;
        pending.swap(_pendingEvents);
    }
    if (f && !pending.empty()) {
        f(std::move(pending));
    }
}

void SerializeScreen::unsubscribe() {
    auto lock = std::unique_lock(_mutex);
    _callback = {};
}

std::string SerializeScreen::clipboardData() {
    PROFILE_FUNCTION();
    return this->request("get/clipboard");
}

void SerializeScreen::clipboardData(std::string text) {
    PROFILE_FUNCTION();
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", "set/clipboard"s);
        arch("value", text);
    }
    send(std::string_view{ss.str()});
}

void SerializeScreen::send(std::string_view str) {
    PROFILE_FUNCTION();
    _connection->write(str);
}

std::string SerializeScreen::request(std::string_view method) {
    PROFILE_FUNCTION();
    auto id = ++_currentRequest;
    {
        auto ss = std::ostringstream{};
        {
            OutArchive oarch{ss};
            oarch("id", id);
            auto methodstr = std::string{method};
            oarch("method", methodstr);
        };
        _connection->write(ss.str());
    }

    {
        auto lock = std::unique_lock(_mutex);

        // The response arrived before started looking for it
        if (_receivedRequest == id) {
            return std::move(_receivedData);
        }

        _cv.wait(lock, [this, id] { return _receivedRequest == id; });
    }

    {
        auto lock = std::unique_lock(_mutex);
        return std::move(_receivedData);
    }
}

void SerializeScreen::receive(std::string_view str) {
    PROFILE_FUNCTION();
    auto ss = std::istringstream{std::string{str}};
    auto arch = InArchive{ss};

    long id = 0;

    if (arch("id", id)) {
        auto lock = std::unique_lock(_mutex);
        _receivedRequest = id;
        _receivedData = arch.get<std::string>("value");
    }
    else {
        std::vector<Event> e;
        arch("events", e);
        auto callback = CallbackT{};
        {
            auto lock = std::unique_lock(_mutex);
            if (!_callback) {
                // Kept until someone subscribes
                _pendingEvents.insert(_pendingEvents.end(), e.begin(), e.end());
                return;
            }
            callback = _callback;
        }
        callback(e);

        return;
    }
    _cv.notify_all();
}
