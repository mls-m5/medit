#pragma once

#include "screen/iconnection.h"
#include <atomic>
#include <boost/asio/ip/tcp.hpp>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

//! A connection over TCP: each message is its length (a native size_t) and
//! its bytes. Messages are read on a thread of their own, and written on
//! another from a queue, so that write() never waits for the network.
class TcpConnection : public IConnection,
                      public std::enable_shared_from_this<TcpConnection> {
public:
    using SocketT = boost::asio::ip::tcp::socket;

    /// More than this waiting to be sent: the other side does not keep up,
    /// and the connection is closed (a client that connects again gets the
    /// whole screen).
    static constexpr size_t maxQueuedBytes = 16 * 1024 * 1024;

    //! Connect to remote server as client
    //! @see TcpServer for hosting
    static std::shared_ptr<TcpConnection> connect(std::string address,
                                                  int port);

    explicit TcpConnection(SocketT socket);

    ~TcpConnection() override;

    void write(std::string_view str) override;
    void subscribe(IConnection::CallbackT) override;
    void unsubscribe() override;
    void close() override;
    void onClose(std::function<void()> f) override;

    /// Stop execution from this thread until the connection is closed
    void waitForClose() override;

private:
    static boost::asio::io_context &context();

    /// Reads messages until the connection closes; then calls the close
    /// callback
    void inLoop();
    void outLoop();
    /// Stops both directions; the threads end. @return whether it was open
    bool shutdown();

    std::mutex _mutex;
    std::function<void(std::string_view)> _callback; ///< Behind _mutex
    /// Received before anyone subscribed (the first is the other side's
    /// hello); given to the first subscriber. Behind _mutex.
    std::vector<std::string> _early;
    /// Held while a message is delivered, so that the early ones and the
    /// next one keep their order. Not _mutex: a callback may write().
    std::mutex _deliver;
    std::function<void()> _closeCallback; ///< Behind _mutex

    std::deque<std::string> _out; ///< Behind _mutex
    size_t _outBytes = 0;         ///< Behind _mutex
    std::condition_variable _outChanged;
    std::atomic<bool> _isClosed = false;

    std::string _buffer;

    SocketT _socket;

    std::thread _inThread;
    std::thread _outThread;

    friend class TcpServer;
};
