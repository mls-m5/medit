#include "tcpserver.h"
#include "core/threadname.h"
#include "tcpconnection.h"
#include <atomic>
#include <mutex>
#include <sys/socket.h>
#include <vector>

using namespace boost::asio;
using namespace boost::asio::ip;
using boost::system::error_code;

struct TcpServer::Impl {
    /// Where to listen: `address` resolved ("localhost" by default, so that
    /// only this machine can connect; "0.0.0.0" for every interface).
    static tcp::endpoint endpoint(const std::string &address, int port) {
        auto resolver = tcp::resolver{TcpConnection::context()};
        auto results = resolver.resolve(address, std::to_string(port));
        if (results.empty()) {
            throw std::runtime_error{"no address " + address};
        }
        return results.begin()->endpoint();
    }

    Impl(const std::string &address, int port)
        : acceptor{TcpConnection::context(), endpoint(address, port)} {
        serverThread = std::thread{[this] {
            setThreadName("tcp server acceptor");
            //            try {
            while (isRunning) {
                tcp::socket socket(TcpConnection::context());

                auto ec = boost::system::error_code{};

                try {
                    acceptor.accept(socket, ec);
                }
                catch (...) {
                    isRunning = false;
                    break;
                }

                if (ec) {
                    if (ec == boost::asio::error::operation_aborted) {
                        isRunning = false;
                        break;
                    }
                }

                if (!isRunning) {
                    break;
                }

                auto connection =
                    std::make_shared<TcpConnection>(std::move(socket));
                {
                    auto lock = std::lock_guard{mutex};
                    std::erase_if(connections,
                                  [](auto &c) { return c.expired(); });
                    connections.push_back(connection);
                }
                callback(connection);

                connection->_inThread =
                    std::thread{[conn = connection.get()] { conn->inLoop(); }};
            }
            //            }
            //            catch (std::exception &e) {
            //                throw e;
            //            }
            isRunning = false;
        }

        };
    }

    std::thread serverThread;

    tcp::acceptor acceptor;

    CallbackT callback;
    std::atomic<bool> isRunning = true;
    std::mutex mutex;
    /// Closed when the server stops; owned by the users
    std::vector<std::weak_ptr<TcpConnection>> connections;
};

TcpServer::TcpServer(const std::string &address, int port)
    : _impl{std::make_unique<Impl>(address, port)} {}

TcpServer::~TcpServer() {
    _impl->isRunning = false;
    // Wakes the accept() the thread waits in; closing alone does not (on
    // Linux), and the join below waited forever.
    ::shutdown(_impl->acceptor.native_handle(), SHUT_RDWR);
    auto ec = boost::system::error_code{};
    _impl->acceptor.close(ec);
    {
        auto lock = std::lock_guard{_impl->mutex};
        for (auto &weak : _impl->connections) {
            if (auto connection = weak.lock()) {
                connection->close();
            }
        }
    }
    _impl->serverThread.join();
}

void TcpServer::accept(CallbackT f) {
    _impl->callback = f;
}
