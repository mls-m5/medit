#include "mls-unit-test/unittest.h"
#include "remote/webserver.h"
#include <boost/asio.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace webserver_test {

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

/// What the server's side of the connections got, from its thread
struct Server {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::string> messages;
    std::vector<std::shared_ptr<IConnection>> connections;
    bool closed = false;

    WebServer::CallbackT accept() {
        return [this](std::shared_ptr<IConnection> connection) {
            connection->subscribe([this](std::string_view text) {
                auto lock = std::lock_guard{mutex};
                messages.emplace_back(text);
                changed.notify_all();
            });
            connection->onClose([this] {
                auto lock = std::lock_guard{mutex};
                closed = true;
                changed.notify_all();
            });
            connection->write("from the server");
            auto lock = std::lock_guard{mutex};
            connections.push_back(std::move(connection));
            changed.notify_all();
        };
    }

    template <typename F>
    bool waitFor(F condition) {
        auto lock = std::unique_lock{mutex};
        return changed.wait_for(lock, std::chrono::seconds{5}, condition);
    }
};

/// A directory of its own, removed afterwards
struct Directory {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("medit-webserver-test-" + std::to_string(::getpid()));

    Directory() {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path / "root");
    }
    ~Directory() {
        auto ec = std::error_code{};
        std::filesystem::remove_all(path, ec);
    }
};

/// A WebSocket to `port` on this machine, asking for `target`
template <typename Decorate = std::nullptr_t>
void handshake(websocket::stream<tcp::socket> &ws,
               int port,
               const std::string &target,
               Decorate decorate = nullptr) {
    auto resolver = tcp::resolver{ws.get_executor()};
    net::connect(ws.next_layer(),
                 resolver.resolve("localhost", std::to_string(port)));
    if constexpr (!std::is_same_v<Decorate, std::nullptr_t>) {
        ws.set_option(websocket::stream_base::decorator(decorate));
    }
    ws.handshake("localhost:" + std::to_string(port), target);
}

/// GET `target`: the status and the body
std::pair<int, std::string> get(int port, const std::string &target) {
    auto context = net::io_context{};
    auto socket = tcp::socket{context};
    auto resolver = tcp::resolver{context};
    net::connect(socket, resolver.resolve("localhost", std::to_string(port)));
    auto request = http::request<http::empty_body>{http::verb::get, target, 11};
    request.set(http::field::host, "localhost");
    http::write(socket, request);
    auto buffer = beast::flat_buffer{};
    auto response = http::response<http::string_body>{};
    http::read(socket, buffer, response);
    return {static_cast<int>(response.result_int()), response.body()};
}

} // namespace webserver_test

TEST_SUIT_BEGIN(WebServer)

TEST_CASE("a WebSocket with the token is a connection, both ways") {
    using namespace webserver_test;
    auto server = Server{};
    auto web = WebServer{{.port = 0, .token = "secret"}};
    web.accept(server.accept());

    auto context = net::io_context{};
    auto ws = websocket::stream<tcp::socket>{context};
    handshake(ws, web.port(), "/ws?token=secret");

    auto buffer = beast::flat_buffer{};
    ws.read(buffer);
    EXPECT_EQ(beast::buffers_to_string(buffer.data()), "from the server");

    ws.write(net::buffer(std::string{"from the client"}));
    ASSERT(server.waitFor([&] { return !server.messages.empty(); }),
           "the server got nothing");
    EXPECT_EQ(server.messages.front(), "from the client");

    ws.close(websocket::close_code::normal);
    EXPECT(server.waitFor([&] { return server.closed; }));
}

TEST_CASE("a WebSocket without the right token is refused") {
    using namespace webserver_test;
    auto server = Server{};
    auto web = WebServer{{.port = 0, .token = "secret"}};
    web.accept(server.accept());

    for (auto target : {"/ws?token=wrong", "/ws", "/other?token=secret"}) {
        auto context = net::io_context{};
        auto ws = websocket::stream<tcp::socket>{context};
        auto refused = false;
        try {
            handshake(ws, web.port(), target);
        }
        catch (const std::exception &) {
            refused = true;
        }
        EXPECT(refused);
    }
    EXPECT(server.connections.empty());
}

TEST_CASE("a WebSocket from another page is refused") {
    using namespace webserver_test;
    auto server = Server{};
    auto web = WebServer{{.port = 0, .token = "secret"}};
    web.accept(server.accept());

    auto context = net::io_context{};
    auto ws = websocket::stream<tcp::socket>{context};
    auto refused = false;
    try {
        handshake(ws, web.port(), "/ws?token=secret", [](auto &request) {
            request.set(http::field::origin, "http://other.example");
        });
    }
    catch (const std::exception &) {
        refused = true;
    }
    EXPECT(refused);
    EXPECT(server.connections.empty());
}

TEST_CASE("files are served from the root and nothing outside it") {
    using namespace webserver_test;
    auto directory = Directory{};
    std::ofstream{directory.path / "root" / "index.html"} << "the page";
    std::ofstream{directory.path / "secret.txt"} << "secret";
    auto web = WebServer{{.port = 0, .root = directory.path / "root"}};

    const auto page = get(web.port(), "/");
    EXPECT_EQ(page.first, 200);
    EXPECT_EQ(page.second, "the page");
    EXPECT_EQ(get(web.port(), "/?token=x").first, 200);
    EXPECT_EQ(get(web.port(), "/../secret.txt").first, 404);
    EXPECT_EQ(get(web.port(), "/%2e%2e/secret.txt").first, 404);
    EXPECT_EQ(get(web.port(), "/missing.js").first, 404);
}

TEST_CASE("a Unix socket works the same, for its owner only") {
    using namespace webserver_test;
    auto directory = Directory{};
    const auto socket = directory.path / "web.sock";
    auto server = Server{};
    auto web = WebServer{{.socket = socket, .token = "secret"}};
    web.accept(server.accept());
    EXPECT_EQ(web.port(), 0);

    const auto permissions = std::filesystem::status(socket).permissions();
    EXPECT((permissions & (std::filesystem::perms::group_all |
                           std::filesystem::perms::others_all)) ==
           std::filesystem::perms::none);

    using unixSocket = net::local::stream_protocol;
    auto context = net::io_context{};
    auto ws = websocket::stream<unixSocket::socket>{context};
    ws.next_layer().connect(unixSocket::endpoint{socket.string()});
    ws.handshake("localhost", "/ws?token=secret");
    auto buffer = beast::flat_buffer{};
    ws.read(buffer);
    EXPECT_EQ(beast::buffers_to_string(buffer.data()), "from the server");
    ws.close(websocket::close_code::normal);
}

TEST_CASE("a message before anyone listens is kept for them") {
    using namespace webserver_test;
    auto mutex = std::mutex{};
    auto changed = std::condition_variable{};
    auto accepted = std::shared_ptr<IConnection>{};
    auto received = std::vector<std::string>{};
    auto web = WebServer{{.port = 0, .token = "secret"}};
    web.accept([&](std::shared_ptr<IConnection> connection) {
        auto lock = std::lock_guard{mutex};
        accepted = std::move(connection); // Not subscribed yet
        changed.notify_all();
    });

    auto context = net::io_context{};
    auto ws = websocket::stream<tcp::socket>{context};
    handshake(ws, web.port(), "/ws?token=secret");
    ws.write(net::buffer(std::string{"hello"}));
    {
        auto lock = std::unique_lock{mutex};
        ASSERT_TRUE(changed.wait_for(lock, std::chrono::seconds{5}, [&] {
            return accepted != nullptr;
        }));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    accepted->subscribe([&](std::string_view text) {
        auto lock = std::lock_guard{mutex};
        received.emplace_back(text);
        changed.notify_all();
    });
    {
        auto lock = std::unique_lock{mutex};
        changed.wait_for(
            lock, std::chrono::seconds{5}, [&] { return !received.empty(); });
    }
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received.front(), "hello");
    ws.close(websocket::close_code::normal);
}

TEST_CASE("random tokens are long and differ") {
    const auto a = randomToken();
    EXPECT_EQ(a.size(), 64u);
    EXPECT_NE(a, randomToken());
}

TEST_SUIT_END
