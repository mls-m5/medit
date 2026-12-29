// A language server client without a process (LspClient with a send
// function, as for a page's server in the browser): what it sends, and the
// answers and notifications it takes through receive().
#include "lsp/lspclient.h"
#include "mls-unit-test/unittest.h"
#include <string>
#include <vector>

namespace lspclientsend_test {

using namespace std::literals;

void ignore(const nlohmann::json) {}

TEST_SUIT_BEGIN(LspClientSend)

TEST_CASE("a request goes to the send function as JSON") {
    auto sent = std::vector<std::string>{};
    auto client =
        lsp::LspClient{[&](std::string text) { sent.push_back(text); }};
    client.request(
        "textDocument/hover"sv,
        nlohmann::json{{"position", {{"line", 1}}}},
        [](const nlohmann::json &) {},
        ignore);
    EXPECT_EQ(sent.size(), 1);
    auto message = nlohmann::json::parse(sent.front());
    EXPECT_EQ(message["method"].get<std::string>(), "textDocument/hover");
    EXPECT_EQ(message["params"]["position"]["line"].get<int>(), 1);
    EXPECT_TRUE(message.contains("id"));
}

TEST_CASE("the answer comes back through receive") {
    auto sent = std::vector<std::string>{};
    auto client =
        lsp::LspClient{[&](std::string text) { sent.push_back(text); }};
    auto result = std::string{};
    client.request(
        "shutdown"sv,
        nlohmann::json{},
        [&](const nlohmann::json &j) {
            result = j["result"].get<std::string>();
        },
        ignore);
    const auto id = nlohmann::json::parse(sent.front())["id"];
    client.receive(
        nlohmann::json{{"jsonrpc", "2.0"}, {"id", id}, {"result", "done"}}
            .dump());
    EXPECT_EQ(result, "done");
}

TEST_CASE("an error answer goes to the error callback") {
    auto sent = std::vector<std::string>{};
    auto client =
        lsp::LspClient{[&](std::string text) { sent.push_back(text); }};
    auto error = std::string{};
    client.request(
        "x"sv,
        nlohmann::json{},
        [](const nlohmann::json &) {},
        [&](const nlohmann::json j) {
            error = j["message"].get<std::string>();
        });
    const auto id = nlohmann::json::parse(sent.front())["id"];
    client.receive(
        nlohmann::json{{"id", id}, {"error", {{"code", 1}, {"message", "no"}}}}
            .dump());
    EXPECT_EQ(error, "no");
}

TEST_CASE("notifications go to their subscribers, other text is ignored") {
    auto client = lsp::LspClient{[](std::string) {}};
    auto method = std::string{};
    client.callback([&](const nlohmann::json &j) {
        method = j["method"].get<std::string>();
    });
    client.receive("not json");
    client.receive(R"({"jsonrpc": "2.0", "method": "window/logMessage",
                       "params": {"type": 3, "message": "hi"}})");
    EXPECT_EQ(method, "window/logMessage");
}

TEST_CASE("nothing but initialize goes before initialized") {
    auto sent = std::vector<std::string>{};
    auto client =
        lsp::LspClient{[&](std::string text) { sent.push_back(text); }};
    // The methods sent, in order, separated by spaces
    auto methods = [&] {
        auto ret = std::string{};
        for (auto &text : sent) {
            auto message = nlohmann::json::parse(text);
            ret += (ret.empty() ? "" : " ") +
                   message.value("method", std::string{});
        }
        return ret;
    };
    client.request(
        "initialize"sv,
        nlohmann::json{},
        [](const nlohmann::json &) {},
        ignore);
    client.notify("textDocument/didOpen"sv, nlohmann::json{});
    client.request(
        "textDocument/completion"sv,
        nlohmann::json{},
        [](const nlohmann::json &) {},
        ignore);
    EXPECT_EQ(methods(), "initialize");

    client.notify("initialized"sv, nlohmann::json::object());
    EXPECT_EQ(methods(),
              "initialize initialized textDocument/didOpen "
              "textDocument/completion");
}

TEST_CASE("an answer its callback cannot read is dropped, not thrown") {
    auto sent = std::vector<std::string>{};
    auto client =
        lsp::LspClient{[&](std::string text) { sent.push_back(text); }};
    client.request(
        "textDocument/signatureHelp"sv,
        nlohmann::json{},
        [](const nlohmann::json &j) {
            // A null where an object was expected throws a type_error
            j["result"].value("activeSignature", 0);
        },
        ignore);
    const auto id = nlohmann::json::parse(sent.front())["id"];
    client.receive(nlohmann::json{{"id", id}, {"result", nullptr}}.dump());
    EXPECT_EQ(sent.size(), 1);
}

TEST_SUIT_END

} // namespace lspclientsend_test
