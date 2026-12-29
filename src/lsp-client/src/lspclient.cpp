#include "lsp/lspclient.h"
#include <iostream>
#include <sstream>

#ifndef __EMSCRIPTEN__
lsp::LspClient::LspClient(std::string command, Connection::ErrorFunctionT error)
    : _connection{std::make_unique<Connection>(
          command,
          [this](auto &in) { inputThread(in); },
          [this]() {
              if (_unexpectedExitCallback) {
                  _unexpectedExitCallback();
              }
          },
          std::move(error))} {}
#endif

lsp::LspClient::LspClient(SendFunctionT send)
    : _send{std::move(send)} {}

bool lsp::LspClient::isRunning() const {
#ifndef __EMSCRIPTEN__
    if (_connection) {
        return *_connection;
    }
#endif
    return static_cast<bool>(_send);
}

void lsp::LspClient::receive(std::string_view message) {
    if (_abort) {
        return;
    }
    auto json = nlohmann::json::parse(message, nullptr, false);
    if (json.is_discarded()) {
        return; // Not JSON: nothing to answer
    }
    handleCaught(json);
}

void lsp::LspClient::handleServerRequest(const nlohmann::json &json) {
    const auto id = json["id"];
    const auto method = json["method"].is_string()
                            ? json["method"].get<std::string>()
                            : std::string{};
    auto handler = RequestHandlerT{};
    {
        auto lock = std::lock_guard{_requestHandlersMutex};
        if (auto found = _requestHandlers.find(method);
            found != _requestHandlers.end()) {
            handler = found->second;
        }
    }
    if (!handler) {
        send({
            {"jsonrpc", "2.0"},
            {"id", id},
            {"error",
             {{"code", -32601}, {"message", "not handled: " + method}}},
        });
        return;
    }
    handler(json.value("params", nlohmann::json{}),
            [this, id](nlohmann::json result) {
                send({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
            });
}

void lsp::LspClient::handleCaught(const nlohmann::json &json) {
    // An answer of an unexpected shape (a null where an object was
    // expected) throws in its callback; on the reader thread that would end
    // the program. The message is dropped instead.
    try {
        handle(json);
    }
    catch (std::exception &e) {
        std::cerr << "lsp: a message from the server could not be handled: "
                  << e.what() << "\n";
    }
}

lsp::LspClient::~LspClient() {
    _abort = true;
}

std::future<void> lsp::LspClient::shutdown() {

    auto exitPromise = std::make_shared<std::promise<void>>();

    if (!isRunning()) {
        exitPromise->set_value(); // Do not wait for anything if the connection
                                  // is closed
        return exitPromise->get_future();
    }

    auto callbackF = [this, exitPromise](nlohmann::json j) {
        exit(); //
        exitPromise->set_value();
    };

    request("shutdown", nlohmann::json{}, callbackF, callbackF);

    return exitPromise->get_future();
}

void lsp::LspClient::exit() {
    _abort = true;
    if (!isRunning()) {
        return;
    }
    notify("exit", nlohmann::json{});
}

void lsp::LspClient::inputThread(std::istream &in) {
    using namespace std::literals;

    size_t contentLength = 0;

    auto contentLengthStr = "Content-Length: "sv;
    auto contentTypeStr = "Content-Type: "sv;

    for (std::string line; std::getline(in, line);) {
        if (_abort) {
            break;
        }
        if (line.empty()) {
            continue;
        }

        if (line.back() == '\r') {
            line.pop_back();
        }

        if (line.empty() || contentLength) {
            auto json = nlohmann::json{};
            in >> json;

            handleCaught(json);

            contentLength = 0;

            continue;
        }

        if (line.rfind(contentLengthStr, 0) == 0) {
            contentLength = std::stol(line.substr(contentLengthStr.size()));
        }

        if (_abort) {
            break;
        }
    }
}

void lsp::LspClient::send(const nlohmann::json &json) {
    if (_send) {
        // Nothing but the initialize request goes before its answer
        // (LSP: "initialized" is the first message after it). Such a server
        // is not waited for, so what is sent meanwhile is held until then.
        // Answers to the server's own requests (no method) are not held.
        const auto method = json.is_object() && json.contains("method") &&
                                    json["method"].is_string()
                                ? json["method"].get<std::string>()
                                : std::string{};
        if (_held && !method.empty() && method != "initialized") {
            _held->push_back(json.dump());
            return;
        }
        _send(json.dump());
        if (method == "initialize") {
            _held.emplace();
        }
        else if (method == "initialized" && _held) {
            auto held = std::move(*_held);
            _held.reset();
            for (auto &message : held) {
                _send(std::move(message));
            }
        }
        return;
    }

    const auto str = [&] {
        auto ss = std::stringstream{};
        ss << std::setw(2) << json;
        return ss.str();
    }();

    if (!isRunning()) {
        throw std::runtime_error{"clangd is not running"};
    }

    auto ss = std::ostringstream{};

    ss << "Content-Length: " << str.length() + 1 << "\r\n";
    ss << "\r\n";
    ss << str;
    ss.flush();

#ifndef __EMSCRIPTEN__
    if (_connection->send(ss.str())) {
        _handling.failAll();
    }
#endif
}
