#pragma once

#include "connection.h"
#include "nlohmann/json.hpp"
#include "requestqueue.h"
#include "subscriptions.h"
#include <future>
#include <istream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace lsp {

struct LspError : public std::runtime_error {
    nlohmann::json content;

    LspError(std::string what, nlohmann::json content)
        : std::runtime_error{what}
        , content{std::move(content)} {}
};

/// Client that makes sense of the raw data from the stream to and from the
/// lsp-server
class LspClient {
public:
    LspClient(const LspClient &) = delete;
    LspClient(LspClient &&) = delete;
    LspClient &operator=(const LspClient &) = delete;
    LspClient &operator=(LspClient &&) = delete;

    /// @param command   the command to start with, including the arguments
    LspClient(std::string command, Connection::ErrorFunctionT error = {});

    /// Each message, as JSON without the Content-Length header
    using SendFunctionT = std::function<void(std::string)>;

    /// A server that is not a process medit starts (a page's, in the
    /// browser): each message goes to `send`, and the server's messages come
    /// back through receive()
    explicit LspClient(SendFunctionT send);

    ~LspClient();

    /// A message from the server, for a client made with a send function:
    /// its JSON, without the Content-Length header. Handled at once, on the
    /// calling thread.
    void receive(std::string_view message);

    using CallbackT = std::function<void(const nlohmann::json &)>;

    /// Callback for unhandled notifications
    void callback(CallbackT f) {
        _callback = f;
    }

    void request(std::string_view method,
                 const nlohmann::json &value,
                 CallbackT callback,
                 std::function<void(const nlohmann::json)> error = 0) {
        auto id = ++_messageId;
        _handling.waitFor(id, callback, error);
        send(method, value, id);
    }

    template <typename ReqT, typename FT>
    void request(const ReqT &value,
                 FT callback,
                 std::function<void(const nlohmann::json)> error = 0) {
        CallbackT f = [callback](const nlohmann::json &json) {
            callback(json["result"]);
        };

        auto id = ++_messageId;
        _handling.waitFor(id, f, error);
        send(value, id);
    }

    /// Send notification from the client to the server
    template <typename T>
    void notify(const T &value) {
        send(T::method, value, -1);
    }

    /// Same as above but specify method
    template <typename T>
    void notify(std::string_view method, const T &value) {
        send(method, value, -1);
    }

    template <typename NotificationT>
    using SubscriptionCallbackT = std::function<void(NotificationT)>;

    template <typename T>
    void subscribe(std::function<void(const T &)> callback) {
        _subscriptions.subscribe<T>(callback);
    }

    template <typename T>
    void unsubscribe() {
        _subscriptions.unsubcribe<T>();
    }

    /// Answers a request from the server (one with an id and a method): its
    /// result, sent when called (later, and from any thread, is fine)
    using RespondT = std::function<void(nlohmann::json result)>;
    using RequestHandlerT =
        std::function<void(const nlohmann::json &params, RespondT respond)>;

    /// What answers the server's requests for `method` (e.g.
    /// "workspace/applyEdit"). Those no handler takes are answered with
    /// MethodNotFound.
    void onRequest(std::string method, RequestHandlerT handler) {
        auto lock = std::lock_guard{_requestHandlersMutex};
        _requestHandlers[std::move(method)] = std::move(handler);
    }

    /// Ask the server to cleanup and prepare for a exit notification
    std::future<void> shutdown();

    /// Shut down the client without cleaning up
    void exit();

    void unexpectedShutdownCallback(Connection::ExitedFunctionT f) {
        _unexpectedExitCallback = f;
    }

private:
    // Specify negative id to send without id
    template <typename T>
    long send(const T &value, long id = -1) {
        if (id >= 0) {
            send({
                {"jsonrpc", "2.0"},
                {"id", id},
                {"method", T::method},
                {"params", value},
            });
        }
        else {
            send({
                {"jsonrpc", "2.0"},
                {"method", T::method},
                {"params", value},
            });
        }
        return id;
    }

    // Alternative way
    void send(std::string_view method,
              const nlohmann::json &json,
              long id = -1) {
        if (id >= 0) {
            send({
                {"jsonrpc", "2.0"},
                {"id", id},
                {"method", method},
                {"params", json},
            });
        }
        else {
            send({
                {"jsonrpc", "2.0"},
                {"method", method},
                {"params", json},
            });
        }
    }

    void inputThread(std::istream &in);

    void handle(const nlohmann::json &json) {
        // From the server: a request (an id and a method) or a
        // notification (a method). Never matched with the client's own
        // requests, whose ids the server's may share.
        if (json.contains("method")) {
            if (json.contains("id")) {
                handleServerRequest(json);
            }
            else if (!_subscriptions(json) && _callback) {
                _callback(json);
            }
            return;
        }
        if (auto f = json.find("error"); f != json.end()) {
            _handling.error(json);
            return;
        }
        if (!_handling(json) && _callback) {
            _callback(json);
        }
    }

    /// A request from the server: to its handler (onRequest), or answered
    /// with MethodNotFound
    void handleServerRequest(const nlohmann::json &json);

    void send(const nlohmann::json &json);

    /// handle(), with what a callback throws caught (and written to stderr)
    void handleCaught(const nlohmann::json &json);

    /// The server is running (always for a send function)
    bool isRunning() const;

    RequestQueue _handling;
    Subscriptions _subscriptions;
    Connection::ExitedFunctionT _unexpectedExitCallback;
#ifndef __EMSCRIPTEN__
    /// The process, or null with a send function (always in the browser)
    std::unique_ptr<Connection> _connection;
#endif
    SendFunctionT _send;
    std::mutex _requestHandlersMutex;
    std::map<std::string, RequestHandlerT> _requestHandlers;
    /// With a send function, between the initialize request and the
    /// initialized notification: the messages that wait for them
    std::optional<std::vector<std::string>> _held;
    static inline long _messageId = 0;
    CallbackT _callback;
    bool _abort = false;
};

} // namespace lsp
