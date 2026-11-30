// The thin client in a browser (docs/web-server-design.md, step 4): no
// editor, only a screen. What the server sends (DeserializeScreen) is drawn
// with the canvas renderer, and the keys go back, over a WebSocket to the
// server that served this page.

#include "screen/canvasscreen.h"
#include "screen/deserializescreen.h"
#include "screen/iconnection.h"
#include "screen/iframescreen.h"
#include "script/staticcommandregister.h"
#include "text/fstring.h"
#include <deque>
#include <emscripten.h>
#include <emscripten/val.h>
#include <emscripten/websocket.h>
#include <memory>
#include <string>

namespace {

using emscripten::val;

/// A connection over the browser's WebSocket. Everything runs on the
/// browser's one thread: messages arrive between frames.
class BrowserWebSocket : public IConnection {
public:
    explicit BrowserWebSocket(const std::string &url) {
        auto attributes = EmscriptenWebSocketCreateAttributes{};
        emscripten_websocket_init_create_attributes(&attributes);
        attributes.url = url.c_str();
        _socket = emscripten_websocket_new(&attributes);
        emscripten_websocket_set_onopen_callback(_socket, this, onOpen);
        emscripten_websocket_set_onmessage_callback(_socket, this, onMessage);
        emscripten_websocket_set_onclose_callback(_socket, this, onClosed);
        emscripten_websocket_set_onerror_callback(_socket, this, onError);
    }

    ~BrowserWebSocket() override {
        emscripten_websocket_delete(_socket);
    }

    BrowserWebSocket(const BrowserWebSocket &) = delete;
    BrowserWebSocket &operator=(const BrowserWebSocket &) = delete;

    void subscribe(CallbackT f) override {
        _callback = std::move(f);
    }
    void unsubscribe() override {
        _callback = {};
    }
    void onClose(std::function<void()> f) override {
        _closeCallback = std::move(f);
    }

    void write(std::string_view data) override {
        if (_closed) {
            return;
        }
        // Kept until the socket is open
        _out.emplace_back(data);
        flush();
    }

    void close() override {
        emscripten_websocket_close(_socket, 1000, "");
    }

    void waitForClose() override {}

private:
    void flush() {
        if (!_open) {
            return;
        }
        while (!_out.empty()) {
            emscripten_websocket_send_utf8_text(_socket, _out.front().c_str());
            _out.pop_front();
        }
    }

    void closed() {
        if (_closed) {
            return;
        }
        _closed = true;
        _open = false;
        if (_closeCallback) {
            _closeCallback();
        }
    }

    static bool onOpen(int, const EmscriptenWebSocketOpenEvent *, void *self) {
        auto &socket = *static_cast<BrowserWebSocket *>(self);
        socket._open = true;
        socket.flush();
        return true;
    }

    static bool onMessage(int,
                          const EmscriptenWebSocketMessageEvent *event,
                          void *self) {
        auto &socket = *static_cast<BrowserWebSocket *>(self);
        if (socket._callback && event->isText && event->numBytes > 0) {
            // The text ends with a NUL that is not part of it
            socket._callback(
                std::string_view{reinterpret_cast<const char *>(event->data),
                                 event->numBytes - 1});
        }
        return true;
    }

    static bool onClosed(int,
                         const EmscriptenWebSocketCloseEvent *,
                         void *self) {
        static_cast<BrowserWebSocket *>(self)->closed();
        return true;
    }

    static bool onError(int,
                        const EmscriptenWebSocketErrorEvent *,
                        void *self) {
        static_cast<BrowserWebSocket *>(self)->closed();
        return true;
    }

    EMSCRIPTEN_WEBSOCKET_T _socket = 0;
    CallbackT _callback;
    std::function<void()> _closeCallback;
    std::deque<std::string> _out;
    bool _open = false;
    bool _closed = false;
};

/// ws://, or wss:// for a page on https, to "ws" next to this page: the
/// same path as the page (also under a proxy's /medit/), with the page's
/// token.
std::string webSocketUrl() {
    auto location = val::global("location");
    auto url = val::global("URL").new_(std::string{"ws"},
                                       location["href"].as<std::string>());
    const auto protocol = location["protocol"].as<std::string>();
    url.set("protocol", std::string{protocol == "https:" ? "wss:" : "ws:"});
    auto params = val::global("URLSearchParams").new_(location["search"]);
    auto token = params.call<val>("get", std::string{"token"});
    url.set("search",
            std::string{"?token="} +
                (token.isNull() ? std::string{} : token.as<std::string>()));
    return url["href"].as<std::string>();
}

/// Said on the page, under the editor
void status(const std::string &text) {
    auto element = val::global("document")
                       .call<val>("getElementById", std::string{"status"});
    if (!element.isNull()) {
        element.set("textContent", text);
    }
}

struct Client {
    std::shared_ptr<IScreen> screen = createCanvasScreen();
    IFrameScreen *frames = dynamic_cast<IFrameScreen *>(screen.get());
    std::shared_ptr<DeserializeScreen> deserialize =
        std::make_shared<DeserializeScreen>(screen);
    std::shared_ptr<BrowserWebSocket> connection =
        std::make_shared<BrowserWebSocket>(webSocketUrl());

    Client() {
        // Asked to be let in: the page asks for a name and a message
        // (web/client.html), and step() sends them once given.
        deserialize->onWho([] {
            auto ask = val::module_property("meditAskWho");
            if (!ask.isUndefined()) {
                ask();
            }
        });
        connection->onClose([] {
            status("disconnected from the server: reload the page to "
                   "connect again");
        });
        connect(*connection, *deserialize);
    }
};

std::unique_ptr<Client> client;

} // namespace

// The editor's commands register themselves (the profiler's, in medit_core);
// the client has no commands, and none of the editor that runs them.
StaticCommandRegister::StaticCommandRegister(std::string, FunctionType) {}
StaticCommandRegister::StaticCommandRegister(std::vector<Entity>) {}

int main() {
    client = std::make_unique<Client>();
    emscripten_set_main_loop(
        [] {
            if (!client) {
                return;
            }
            auto introduce = val::module_property("meditIntroduce");
            if (!introduce.isUndefined() && !introduce.isNull()) {
                client->deserialize->introduce(
                    introduce["name"].as<std::string>(),
                    introduce["message"].as<std::string>());
                val::global("Module").set("meditIntroduce", val::null());
            }
            if (client->frames) {
                client->frames->step();
            }
        },
        0,
        false);
    return 0;
}
