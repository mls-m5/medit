#pragma once

#include "screen/iconnection.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

/// medit over HTTP and WebSocket (docs/web-server-design.md, step 3): the
/// client's files over plain HTTP, and each WebSocket on /ws a connection
/// (one protocol message per WebSocket message). On TCP, on a Unix socket
/// (for a tunnel and nginx, docs/collaboration-design.md), or both.
///
/// Everything runs on one thread of its own; a connection's messages are
/// received on it, and write() may be called from any thread.
class WebServer {
public:
    using CallbackT = std::function<void(std::shared_ptr<IConnection>)>;

    struct Options {
        /// Where to listen on TCP ("localhost": this machine only)
        std::string address = "localhost";
        /// The TCP port (0: any free one, see port()); none: no TCP
        std::optional<int> port;
        /// A Unix socket to listen on as well; empty: none
        std::filesystem::path socket;
        /// The client's files; empty: none are served
        std::filesystem::path root;
        /// Required on /ws as ?token=...
        std::string token;
    };

    explicit WebServer(Options options);
    ~WebServer();

    WebServer(const WebServer &) = delete;
    WebServer(WebServer &&) = delete;
    WebServer &operator=(const WebServer &) = delete;
    WebServer &operator=(WebServer &&) = delete;

    /// Called on the server's thread for each new connection
    void accept(CallbackT f);

    /// The TCP port listened on, 0 without TCP
    int port() const;

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

/// A random token for the address (64 hexadecimal digits)
std::string randomToken();
