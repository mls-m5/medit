#include "tcpconnection.h"
#include "core/meditlog.h"
#include "core/threadname.h"
#include <boost/asio/connect.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/write.hpp>
#include <cstring>

using namespace boost::asio;
using namespace boost::asio::ip;
using boost::system::error_code;

TcpConnection::TcpConnection(SocketT socket)
    : _socket{std::move(socket)} {
    _outThread = std::thread{[this] { outLoop(); }};
}

void TcpConnection::inLoop() {
    setThreadName("tcp in");
    // Kept alive while reading; the last owner may let go meanwhile.
    auto self = shared_from_this();
    while (!_isClosed) {
        auto header = std::array<char, sizeof(size_t)>{};
        auto ec = error_code{};
        read(_socket, buffer(header), ec);
        if (ec) {
            break;
        }
        size_t length = 0;
        std::memcpy(&length, header.data(), sizeof(length));
        _buffer.resize(length);
        read(_socket, buffer(_buffer), ec);
        if (ec) {
            break;
        }

        auto delivering = std::lock_guard{_deliver};
        auto callback = std::function<void(std::string_view)>{};
        {
            auto lock = std::lock_guard{_mutex};
            callback = _callback;
            if (!callback) {
                _early.push_back(_buffer); // Kept for the subscriber
                continue;
            }
        }
        callback(_buffer);
    }

    shutdown();
    auto closed = std::function<void()>{};
    {
        auto lock = std::lock_guard{_mutex};
        closed = std::move(_closeCallback);
    }
    if (closed) {
        closed();
    }
}

void TcpConnection::outLoop() {
    setThreadName("tcp out");
    while (true) {
        auto message = std::string{};
        {
            auto lock = std::unique_lock{_mutex};
            _outChanged.wait(lock,
                             [this] { return _isClosed || !_out.empty(); });
            if (_isClosed) {
                return;
            }
            message = std::move(_out.front());
            _out.pop_front();
            _outBytes -= message.size();
        }
        auto ec = error_code{};
        boost::asio::write(_socket, buffer(message), ec);
        if (ec) {
            shutdown();
            return;
        }
    }
}

void TcpConnection::subscribe(IConnection::CallbackT f) {
    auto delivering = std::lock_guard{_deliver};
    auto early = std::vector<std::string>{};
    {
        auto lock = std::lock_guard{_mutex};
        _callback = f;
        early.swap(_early);
    }
    // What came before, in order, before anything newer
    for (auto &message : early) {
        if (f) {
            f(message);
        }
    }
}

void TcpConnection::unsubscribe() {
    // After this, no message is being delivered to the old callback
    auto delivering = std::lock_guard{_deliver};
    auto lock = std::lock_guard{_mutex};
    _callback = {};
}

void TcpConnection::onClose(std::function<void()> f) {
    auto lock = std::lock_guard{_mutex};
    _closeCallback = std::move(f);
}

bool TcpConnection::shutdown() {
    auto lock = std::lock_guard{_mutex};
    if (_isClosed.exchange(true)) {
        return false;
    }
    // Wakes the threads waiting to read or write; the socket itself is
    // closed when the connection is destroyed.
    auto ec = error_code{};
    _socket.shutdown(tcp::socket::shutdown_both, ec);
    _out.clear();
    _outBytes = 0;
    _outChanged.notify_all();
    return true;
}

void TcpConnection::close() {
    shutdown();
}

void TcpConnection::write(std::string_view str) {
    auto message = std::string(sizeof(size_t) + str.size(), '\0');
    const size_t length = str.size();
    std::memcpy(message.data(), &length, sizeof(length));
    std::memcpy(message.data() + sizeof(length), str.data(), str.size());

    {
        auto lock = std::lock_guard{_mutex};
        if (_isClosed) {
            return;
        }
        if (_outBytes + message.size() <= maxQueuedBytes) {
            _outBytes += message.size();
            _out.push_back(std::move(message));
            _outChanged.notify_one();
            return;
        }
    }
    log(Channel::server, LogLevel::warning)
        << "a connection does not keep up; it is closed";
    shutdown();
}

std::shared_ptr<TcpConnection> TcpConnection::connect(std::string address,
                                                      int port) {

    // Preserve the old query's default address-family filtering.
    auto endpoints = tcp::resolver{context()}.resolve(
        address, std::to_string(port), tcp::resolver::address_configured);

    auto s = SocketT{context()};
    boost::asio::connect(s, endpoints);

    auto ret = std::make_shared<TcpConnection>(std::move(s));
    ret->_inThread = std::thread{[conn = ret.get()] { conn->inLoop(); }};

    return ret;
}

TcpConnection::~TcpConnection() {
    shutdown();
    // The reading thread may hold the last reference, and end up here.
    for (auto *thread : {&_inThread, &_outThread}) {
        if (!thread->joinable()) {
            continue;
        }
        if (thread->get_id() == std::this_thread::get_id()) {
            thread->detach();
        }
        else {
            thread->join();
        }
    }
    auto ec = error_code{};
    _socket.close(ec);
}

void TcpConnection::waitForClose() {
    while (!_isClosed) {
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }
}

io_context &TcpConnection::context() {
    static io_context context;
    return context;
}
