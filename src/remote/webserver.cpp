#include "webserver.h"
#include "core/meditlog.h"
#include "core/threadname.h"
#include <atomic>
#include <boost/asio.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>
#include <deque>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using unixSocket = net::local::stream_protocol;

namespace webserver_detail {

/// Beast's string_view (Boost's) as the standard one
std::string_view sv(boost::beast::string_view s) {
    return {s.data(), s.size()};
}

/// More than this waiting to be sent: the client does not keep up, and is
/// closed (as TcpConnection)
constexpr size_t maxQueuedBytes = 16 * 1024 * 1024;
/// A client's message is an event list; nothing near this
constexpr size_t maxMessageBytes = 1024 * 1024;

bool sameToken(std::string_view a, std::string_view b) {
    // The same time whatever the first difference is
    auto difference = a.size() ^ b.size();
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        difference |= static_cast<size_t>(a[i] ^ b[i]);
    }
    return difference == 0 && !a.empty();
}

/// The value of `name` in the query of `target` ("/ws?token=abc")
std::string queryValue(std::string_view target, std::string_view name) {
    auto query = target.find('?');
    if (query == std::string_view::npos) {
        return {};
    }
    auto rest = target.substr(query + 1);
    while (!rest.empty()) {
        auto end = rest.find('&');
        auto pair = rest.substr(0, end);
        if (auto equals = pair.find('='); equals != std::string_view::npos &&
                                          pair.substr(0, equals) == name) {
            return std::string{pair.substr(equals + 1)};
        }
        if (end == std::string_view::npos) {
            break;
        }
        rest = rest.substr(end + 1);
    }
    return {};
}

std::string_view pathOf(std::string_view target) {
    return target.substr(0, target.find('?'));
}

/// "http://host:8080" -> "host:8080"
std::string_view hostOfOrigin(std::string_view origin) {
    if (auto scheme = origin.find("://"); scheme != std::string_view::npos) {
        origin = origin.substr(scheme + 3);
    }
    return origin.substr(0, origin.find('/'));
}

std::string contentType(const std::filesystem::path &path) {
    const auto extension = path.extension().string();
    if (extension == ".html") {
        return "text/html; charset=utf-8";
    }
    if (extension == ".js") {
        return "text/javascript";
    }
    if (extension == ".wasm") {
        return "application/wasm";
    }
    if (extension == ".css") {
        return "text/css";
    }
    return "application/octet-stream";
}

/// The file under `root` that `path` names, or none: no "..", no
/// escapes, nothing outside the root.
std::optional<std::filesystem::path> fileFor(const std::filesystem::path &root,
                                             std::string_view path) {
    if (root.empty() || path.find('%') != std::string_view::npos ||
        path.find('\\') != std::string_view::npos) {
        return std::nullopt;
    }
    auto relative = std::filesystem::path{};
    auto rest = path;
    while (!rest.empty()) {
        auto end = rest.find('/');
        auto part = rest.substr(0, end);
        if (part == "..") {
            return std::nullopt;
        }
        if (!part.empty() && part != ".") {
            relative /= std::string{part};
        }
        if (end == std::string_view::npos) {
            break;
        }
        rest = rest.substr(end + 1);
    }
    if (relative.empty() || path.ends_with('/')) {
        relative /= "index.html";
    }
    auto file = root / relative;
    if (!std::filesystem::is_regular_file(file)) {
        return std::nullopt;
    }
    return file;
}

/// What the server closes at once when it stops, so that nothing is left
/// for its thread to do
class Closeable {
public:
    Closeable() = default;
    Closeable(const Closeable &) = delete;
    Closeable &operator=(const Closeable &) = delete;
    virtual ~Closeable() = default;
    /// On the server's thread
    virtual void closeHard() = 0;
};

template <class Socket>
class WebSocketConnection
    : public IConnection,
      public Closeable,
      public std::enable_shared_from_this<WebSocketConnection<Socket>> {
public:
    /// `context`: kept while this lives, as the stream needs it when
    /// destroyed, and a user may hold this after the server is gone
    WebSocketConnection(std::shared_ptr<net::io_context> context, Socket socket)
        : _context{std::move(context)}
        , _ws{std::move(socket)} {}

    void closeHard() override {
        closed();
    }

    void start(http::request<http::string_body> request) {
        _ws.text(true);
        _ws.read_message_max(maxMessageBytes);
        _ws.async_accept(
            request, [self = this->shared_from_this()](beast::error_code ec) {
                if (ec) {
                    self->closed();
                    return;
                }
                self->_open = true;
                self->writeNext();
                self->read();
            });
    }

    void subscribe(CallbackT f) override {
        // What came before anyone subscribed (the hello), in order, before
        // anything newer
        auto delivering = std::lock_guard{_deliver};
        auto early = std::vector<std::string>{};
        {
            auto lock = std::lock_guard{_mutex};
            _callback = f;
            early.swap(_early);
        }
        for (auto &message : early) {
            if (f) {
                f(message);
            }
        }
    }

    void unsubscribe() override {
        auto delivering = std::lock_guard{_deliver};
        auto lock = std::lock_guard{_mutex};
        _callback = {};
    }

    void onClose(std::function<void()> f) override {
        auto lock = std::lock_guard{_mutex};
        _closeCallback = std::move(f);
    }

    void write(std::string_view data) override {
        if (_isClosed) {
            return;
        }
        net::post(_ws.get_executor(),
                  [self = this->shared_from_this(),
                   message = std::string{data}]() mutable {
                      self->queue(std::move(message));
                  });
    }

    void close() override {
        net::post(_ws.get_executor(),
                  [self = this->shared_from_this()] { self->closeNow(); });
    }

    void waitForClose() override {
        while (!_isClosed) {
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
    }

private:
    // On the server's thread from here on

    void read() {
        _ws.async_read(
            _in,
            [self = this->shared_from_this()](beast::error_code ec, size_t) {
                if (ec) {
                    self->closed();
                    return;
                }
                auto text = beast::buffers_to_string(self->_in.data());
                self->_in.consume(self->_in.size());
                {
                    auto delivering = std::lock_guard{self->_deliver};
                    auto callback = CallbackT{};
                    {
                        auto lock = std::lock_guard{self->_mutex};
                        callback = self->_callback;
                        if (!callback) {
                            self->_early.push_back(text); // For subscribe()
                        }
                    }
                    if (callback) {
                        callback(text);
                    }
                }
                self->read();
            });
    }

    void queue(std::string message) {
        if (_isClosed) {
            return;
        }
        _outBytes += message.size();
        if (_outBytes > maxQueuedBytes) {
            log(Channel::server, LogLevel::warning)
                << "a connection does not keep up; it is closed";
            closeNow();
            return;
        }
        _out.push_back(std::move(message));
        if (_out.size() == 1) {
            writeNext();
        }
    }

    void writeNext() {
        if (!_open || _out.empty() || _writing) {
            return;
        }
        _writing = true;
        _ws.async_write(
            net::buffer(_out.front()),
            [self = this->shared_from_this()](beast::error_code ec, size_t) {
                self->_writing = false;
                if (ec) {
                    self->closed();
                    return;
                }
                self->_outBytes -= self->_out.front().size();
                self->_out.pop_front();
                self->writeNext();
            });
    }

    void closeNow() {
        if (_isClosed) {
            return;
        }
        if (_open) {
            _ws.async_close(websocket::close_code::normal,
                            [self = this->shared_from_this()](
                                beast::error_code) { self->closed(); });
        }
        else {
            closed();
        }
    }

    /// Once: the connection is over; whoever listens is told
    void closed() {
        if (_isClosed.exchange(true)) {
            return;
        }
        _out.clear();
        auto ec = beast::error_code{};
        beast::get_lowest_layer(_ws).close(ec);
        auto callback = std::function<void()>{};
        {
            auto lock = std::lock_guard{_mutex};
            callback = std::move(_closeCallback);
        }
        if (callback) {
            callback();
        }
    }

    std::shared_ptr<net::io_context> _context; ///< Before _ws: outlives it
    websocket::stream<Socket> _ws;
    beast::flat_buffer _in;
    std::deque<std::string> _out;
    size_t _outBytes = 0;
    bool _open = false;
    bool _writing = false;
    std::atomic<bool> _isClosed = false;

    std::mutex _mutex;
    CallbackT _callback;             ///< Behind _mutex
    std::vector<std::string> _early; ///< Before a subscriber; _mutex
    std::mutex _deliver; ///< Held while delivering (see TcpConnection)
    std::function<void()> _closeCallback; ///< Behind _mutex
};

} // namespace webserver_detail

using namespace webserver_detail;

struct WebServer::Impl {
    Options options;
    std::shared_ptr<net::io_context> context =
        std::make_shared<net::io_context>();
    /// One for each address the name gives ("localhost": 127.0.0.1 and ::1,
    /// so that a browser trying either gets in). A deque: acceptLoop keeps
    /// references.
    std::deque<tcp::acceptor> tcpAcceptors;
    std::optional<unixSocket::acceptor> localAcceptor;
    std::thread thread;

    std::mutex mutex;
    CallbackT callback; ///< Behind mutex
    /// To close when the server stops; the server's thread only
    std::vector<std::weak_ptr<Closeable>> open;

    explicit Impl(Options o)
        : options{std::move(o)} {
        if (options.port) {
            auto resolver = tcp::resolver{*context};
            auto results = resolver.resolve(options.address,
                                            std::to_string(*options.port));
            auto error = std::string{"no address " + options.address};
            auto port = static_cast<unsigned short>(*options.port);
            for (auto &result : results) {
                auto endpoint = result.endpoint();
                // Port 0 (any free one): the same for every address
                endpoint.port(port);
                try {
                    auto acceptor = tcp::acceptor{*context};
                    acceptor.open(endpoint.protocol());
                    acceptor.set_option(net::socket_base::reuse_address{true});
                    if (endpoint.address().is_v6()) {
                        acceptor.set_option(net::ip::v6_only{true});
                    }
                    acceptor.bind(endpoint);
                    acceptor.listen();
                    port = acceptor.local_endpoint().port();
                    tcpAcceptors.push_back(std::move(acceptor));
                    acceptLoop(tcpAcceptors.back());
                }
                catch (const std::exception &e) {
                    error = endpoint.address().to_string() + ": " + e.what();
                }
            }
            if (tcpAcceptors.empty()) {
                throw std::runtime_error{error};
            }
        }
        if (!options.socket.empty()) {
            // Only a socket left from an earlier run is replaced, never
            // another kind of file.
            if (std::filesystem::is_socket(options.socket)) {
                std::filesystem::remove(options.socket);
            }
            localAcceptor.emplace(
                *context, unixSocket::endpoint{options.socket.string()});
            // Only this user: a tunnel (ssh -R) runs as them
            std::filesystem::permissions(
                options.socket,
                std::filesystem::perms::owner_read |
                    std::filesystem::perms::owner_write,
                std::filesystem::perm_options::replace);
            acceptLoop(*localAcceptor);
        }
        thread = std::thread{[this] {
            setThreadName("web server");
            context->run();
        }};
    }

    ~Impl() {
        // Everything closed: the thread's work runs out and run() returns.
        net::post(*context, [this] {
            auto ec = beast::error_code{};
            for (auto &acceptor : tcpAcceptors) {
                acceptor.close(ec);
            }
            if (localAcceptor) {
                localAcceptor->close(ec);
            }
            for (auto &weak : open) {
                if (auto closeable = weak.lock()) {
                    closeable->closeHard();
                }
            }
        });
        thread.join();
        if (!options.socket.empty()) {
            auto ec = std::error_code{};
            std::filesystem::remove(options.socket, ec);
        }
    }

    void track(std::shared_ptr<Closeable> closeable) {
        std::erase_if(open, [](auto &c) { return c.expired(); });
        open.push_back(std::move(closeable));
    }

    template <class Acceptor>
    void acceptLoop(Acceptor &acceptor) {
        acceptor.async_accept(
            [this, &acceptor](beast::error_code ec, auto socket) {
                if (ec) {
                    return; // Closed
                }
                auto session = std::make_shared<HttpSession<decltype(socket)>>(
                    std::move(socket), *this);
                track(session);
                session->read();
                acceptLoop(acceptor);
            });
    }

    void connected(std::shared_ptr<IConnection> connection) {
        auto f = CallbackT{};
        {
            auto lock = std::lock_guard{mutex};
            f = callback;
        }
        if (f) {
            f(std::move(connection));
        }
    }

    /// One HTTP connection: files until it asks for a WebSocket
    template <class Socket>
    class HttpSession
        : public Closeable,
          public std::enable_shared_from_this<HttpSession<Socket>> {
    public:
        void closeHard() override {
            auto ec = beast::error_code{};
            _socket.close(ec);
        }

        HttpSession(Socket socket, Impl &server)
            : _socket{std::move(socket)}
            , _server{server} {}

        void read() {
            _request = {};
            http::async_read(_socket,
                             _buffer,
                             _request,
                             [self = this->shared_from_this()](
                                 beast::error_code ec, size_t) {
                                 if (!ec) {
                                     self->handle();
                                 }
                             });
        }

    private:
        void handle() {
            if (websocket::is_upgrade(_request)) {
                upgrade();
                return;
            }
            if (_request.method() != http::verb::get &&
                _request.method() != http::verb::head) {
                respond(http::status::method_not_allowed, "");
                return;
            }
            auto file =
                fileFor(_server.options.root, pathOf(sv(_request.target())));
            if (!file) {
                respond(http::status::not_found, "Not found\n");
                return;
            }
            auto in = std::ifstream(file->string(), std::ios::binary);
            auto content = std::string{std::istreambuf_iterator<char>{in}, {}};
            respond(http::status::ok, std::move(content), contentType(*file));
        }

        void upgrade() {
            const auto target = sv(_request.target());
            if (!pathOf(target).ends_with("/ws") ||
                !sameToken(queryValue(target, "token"),
                           _server.options.token)) {
                log(Channel::server, LogLevel::warning)
                    << "refused a connection without the right token";
                respond(http::status::forbidden, "Forbidden\n");
                return;
            }
            // Another page in the same browser must not connect.
            if (auto origin = _request.find(http::field::origin);
                origin != _request.end()) {
                const auto host = _request[http::field::host];
                if (hostOfOrigin(sv(origin->value())) != sv(host)) {
                    log(Channel::server, LogLevel::warning)
                        << "refused a connection from another page ("
                        << origin->value() << ")";
                    respond(http::status::forbidden, "Forbidden\n");
                    return;
                }
            }
            auto connection = std::make_shared<WebSocketConnection<Socket>>(
                _server.context, std::move(_socket));
            _server.track(connection);
            connection->start(std::move(_request));
            _server.connected(std::move(connection));
        }

        void respond(http::status status,
                     std::string body,
                     std::string type = "text/plain; charset=utf-8") {
            auto response = std::make_shared<http::response<http::string_body>>(
                status, _request.version());
            response->set(http::field::content_type, type);
            response->set(http::field::cache_control, "no-cache");
            response->keep_alive(_request.keep_alive() &&
                                 status == http::status::ok);
            if (_request.method() != http::verb::head) {
                response->body() = std::move(body);
            }
            response->prepare_payload();
            http::async_write(_socket,
                              *response,
                              [self = this->shared_from_this(),
                               response](beast::error_code ec, size_t) {
                                  if (!ec && response->keep_alive()) {
                                      self->read();
                                      return;
                                  }
                                  auto ignored = beast::error_code{};
                                  self->_socket.shutdown(
                                      net::socket_base::shutdown_send, ignored);
                              });
        }

        Socket _socket;
        Impl &_server;
        beast::flat_buffer _buffer;
        http::request<http::string_body> _request;
    };
};

WebServer::WebServer(Options options)
    : _impl{std::make_unique<Impl>(std::move(options))} {}

WebServer::~WebServer() = default;

void WebServer::accept(CallbackT f) {
    auto lock = std::lock_guard{_impl->mutex};
    _impl->callback = std::move(f);
}

int WebServer::port() const {
    return _impl->tcpAcceptors.empty()
               ? 0
               : _impl->tcpAcceptors.front().local_endpoint().port();
}

std::string randomToken() {
    auto device = std::random_device{};
    auto ss = std::ostringstream{};
    ss << std::hex;
    for (int i = 0; i < 8; ++i) {
        ss.width(8);
        ss.fill('0');
        ss << device();
    }
    return ss.str();
}
