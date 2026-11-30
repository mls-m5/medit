#include "serializescreen.h"
#include "core/inarchive.h"
#include "core/meditlog.h"
#include "core/outarchive.h"
#include "core/profiler.h"
#include "core/version.h"
#include "screen/hello.h"
#include "syntax/palette.h"
#include <iostream>
#include <sstream>
#include <string_view>

using namespace std::literals;

SerializeScreen::SerializeScreen(std::shared_ptr<IConnection> connection)
    : _connection{connection} {
    connection->subscribe([this](std::string_view str) { receive(str); });
    // First: which version this is (docs/version-design.md)
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        writeHello(arch, meditVersion());
    }
    send(ss.str());
}

SerializeScreen::~SerializeScreen() {
    _connection->unsubscribe();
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
    // Held while a callback runs (receive), so that once unsubscribe()
    // returns no event reaches the old one.
    auto lock = std::unique_lock(_callbackMutex);
    _callback = std::move(f);
    if (_callback && !_pendingEvents.empty()) {
        auto pending = std::move(_pendingEvents);
        _pendingEvents.clear();
        _callback(std::move(pending));
    }
}

void SerializeScreen::unsubscribe() {
    auto lock = std::unique_lock(_callbackMutex);
    _callback = {};
}

std::string SerializeScreen::clipboardData() {
    PROFILE_FUNCTION();
    // What the client's clipboard has, or what was copied here last when
    // it does not answer in time.
    if (auto text = request("get/clipboard")) {
        return std::move(*text);
    }
    return _copied;
}

void SerializeScreen::clipboardData(std::string text) {
    PROFILE_FUNCTION();
    _copied = text;
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", "set/clipboard"s);
        arch("value", text);
    }
    send(std::string_view{ss.str()});
}

void SerializeScreen::askWho() {
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", "who"s);
    }
    send(ss.str());
}

void SerializeScreen::onIntroduce(
    std::function<void(std::string, std::string)> f) {
    auto lock = std::unique_lock(_callbackMutex);
    _introduced = std::move(f);
}

void SerializeScreen::send(std::string_view str) {
    PROFILE_FUNCTION();
    _connection->write(str);
}

std::optional<std::string> SerializeScreen::request(std::string_view method) {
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

    // The editor waits for the answer: not for long, and not for a client
    // that is gone.
    auto lock = std::unique_lock(_mutex);
    if (!_cv.wait_for(lock, requestTimeout, [this, id] {
            return _receivedRequest == id;
        })) {
        return std::nullopt;
    }
    return std::move(_receivedData);
}

void SerializeScreen::receive(std::string_view str) {
    PROFILE_FUNCTION();
    // From the network: a message that can't be read is dropped, and must
    // not end the server.
    try {
        handle(str);
    }
    catch (const std::exception &e) {
        log(Channel::server, LogLevel::warning)
            << "a client sent a message that can't be read: " << e.what();
    }
}

void SerializeScreen::handle(std::string_view str) {
    auto ss = std::istringstream{std::string{str}};
    auto arch = InArchive{ss};

    if (arch.get<std::string>("method") == "hello") {
        auto version = readHello(arch);
        if (!version || !version->compatible(meditVersion())) {
            log(Channel::server, LogLevel::warning)
                << "refused a client of version "
                << (version ? version->text() : std::string{"unknown"})
                << "; this is " << meditVersion().text();
            _connection->close();
            return;
        }
        log(Channel::server) << "a client of version " << version->text();
        _greeted = true;
        return;
    }
    if (!_greeted) {
        return; // Nothing before a hello that can talk to this
    }

    if (arch.get<std::string>("method") == "introduce") {
        auto name = std::string{};
        auto message = std::string{};
        arch("name", name);
        arch("message", message);
        auto lock = std::unique_lock(_callbackMutex);
        if (_introduced) {
            _introduced(std::move(name), std::move(message));
        }
        return;
    }

    long id = 0;

    if (arch("id", id)) {
        auto lock = std::unique_lock(_mutex);
        _receivedRequest = id;
        _receivedData = arch.get<std::string>("value");
    }
    else {
        std::vector<Event> e;
        arch("events", e);
        auto lock = std::unique_lock(_callbackMutex);
        if (!_callback) {
            // Kept until someone subscribes
            _pendingEvents.insert(_pendingEvents.end(), e.begin(), e.end());
            return;
        }
        _callback(std::move(e));
        return;
    }
    _cv.notify_all();
}
