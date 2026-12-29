#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lsp {
class LspClient;
}

struct LspConfiguration {
    LspConfiguration(const LspConfiguration &) = default;
    LspConfiguration(LspConfiguration &&) = default;
    LspConfiguration &operator=(const LspConfiguration &) = default;
    LspConfiguration &operator=(LspConfiguration &&) = default;
    //    LspConfiguration() = default;
    ~LspConfiguration() = default;

    // This is the entry point. clangd uses compile_commands.json in
    // `buildDir` (the project's ${BUILD_DIR}) if it is there.
    static std::optional<LspConfiguration> getConfiguration(
        std::filesystem::path path, std::filesystem::path buildDir = {});

    using ConnectFunctionT = std::function<std::unique_ptr<lsp::LspClient>()>;

    /// A server that is not a program medit starts (a page's server in the
    /// browser, docs/embed-design.md "Language servers"): `connect` makes
    /// its client (LspClient with a send function). It is used for files
    /// with these extensions (".msp"), before the built-in servers.
    /// How many servers addServer has added: a plugin that found no server
    /// for an extension looks again when it changes
    static size_t addedServerCount();

    static void addServer(std::vector<std::filesystem::path> extensions,
                          std::string name,
                          std::string languageId,
                          ConnectFunctionT connect);

    std::string command;

    /// What its diagnostics are published as
    std::string name = "clangd";

    /// The languageId of its documents (textDocument/didOpen)
    std::string languageId = "cpp";

    std::function<bool(std::filesystem::path)> isFileSupported;

    /// Set for a server added with addServer: makes its client, instead of
    /// starting `command`
    ConnectFunctionT connect;

private:
    /// Get the lsp configuration for the typical extension
    //    LspConfiguration(std::filesystem::path extension);
    LspConfiguration() = default;
};
