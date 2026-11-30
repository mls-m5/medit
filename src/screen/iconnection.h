#pragma once

#include <functional>
#include <string_view>

class IConnection {
public:
    IConnection() = default;
    virtual ~IConnection() = default;

    IConnection(const IConnection &) = delete;
    IConnection(IConnection &&) = delete;
    IConnection &operator=(const IConnection &) = delete;
    IConnection &operator=(IConnection &&) = delete;

    using CallbackT = std::function<void(std::string_view)>;

    //! Listen to received data
    virtual void subscribe(CallbackT callback) = 0;

    virtual void unsubscribe() = 0;

    //! stop listening
    virtual void close() = 0;

    virtual void write(std::string_view data) = 0;

    /// Called once when the other side closes the connection or it fails,
    /// on the connection's own thread. Not every connection reports it.
    virtual void onClose(std::function<void()>) {}

    /// For the object that owns the connection, if the object does not own the
    ///  connection it should just return immediately
    virtual void waitForClose() = 0;
};

inline void connect(IConnection &a, IConnection &b) {
    a.subscribe([&b](auto data) { b.write(data); });
    b.subscribe([&a](auto data) { a.write(data); });
}
