#include "lsp/lspclient.h"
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
    handle(json);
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

            handle(json);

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
        _send(json.dump());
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
