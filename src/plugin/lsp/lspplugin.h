
#include "completion/icompletionsource.h"
#include "core/coreenvironment.h"
#include "lspconfiguration.h"
#include "lsptext.h"
#include "navigation/inavigation.h"
#include "nlohmann/json.hpp"
#include "script/ienvironment.h"
#include "syntax/ihighlight.h"
#include "syntax/irename.h"
#include "text/buffer.h"
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace lsp {
class LspClient;
}

/// TODO: Make more generic to handle other languages language servers
class LspPlugin {
public:
    LspPlugin(CoreEnvironment *core);

    LspPlugin(const LspPlugin &) = delete;
    LspPlugin(LspPlugin &&) = delete;
    LspPlugin &operator=(const LspPlugin &) = delete;
    LspPlugin &operator=(LspPlugin &&) = delete;

    ~LspPlugin();

    [[nodiscard]] lsp::LspClient *client(std::filesystem::path path) {
        if (auto i = instance(path)) {
            return i->client.get();
        }

        /// Create new client here if it does not exist
        return nullptr;
    }

    [[nodiscard]] CoreEnvironment &core() {
        return *_core;
    }

    [[nodiscard]] const LspConfiguration *config(
        std::filesystem::path path) const {
        if (auto i = instance(path)) {
            return &i->config;
        }
        return nullptr;
    }

    bool updateBuffer(Buffer &);

    /// What is under the cursor, in a note over it (the command hover)
    void hover(std::shared_ptr<IEnvironment> env);

    /// The signature of the call being typed, in a note (signature_help:
    /// typing ( or , asks for it, MainWindow::signatureOnTyping)
    void signatureHelp(std::shared_ptr<IEnvironment> env);

    /// The server's formatting of the whole file (format_document), as one
    /// change that can be undone
    void formatDocument(std::shared_ptr<IEnvironment> env);

    /// The server's fixes and refactorings at the cursor (code_actions,
    /// Alt+Enter), in a list to choose one from
    void codeActions(std::shared_ptr<IEnvironment> env);

    /// Makes a code action: its edit, then its command (the server then
    /// asks for its edit with workspace/applyEdit)
    void applyCodeAction(std::shared_ptr<IEnvironment> env,
                         const lsptext::CodeAction &action);

    static void registerPlugin(CoreEnvironment &core, Plugins &);

    struct Instance {
        Instance(const Instance &) = delete;
        Instance &operator=(const Instance &) = delete;

        Instance(LspConfiguration, LspPlugin *parent);

        Instance &operator=(Instance &&) = default;
        Instance(Instance &&) = default;
        ~Instance() = default;

        LspConfiguration config;
        std::unique_ptr<lsp::LspClient> client;
        /// The server's, from its answer to initialize (empty until then)
        nlohmann::json capabilities;
        /// The semantic tokens' types (the legend), when it has them
        std::vector<std::string> tokenTypes;

        /// The characters `provider` (e.g. "completionProvider") lists as
        /// its triggerCharacters
        std::string triggerCharacters(std::string_view provider) const;
    };

    /// The buffer has been coloured by its server's semantic tokens: its
    /// colours are kept while it is edited, until the next tokens come
    [[nodiscard]] bool hasSemanticColours(Buffer &buffer) const {
        return _semanticColoured.contains(buffer.path().string());
    }

    [[nodiscard]] Instance *instance(std::filesystem::path path) {
        // A server added since (a page's, LspConfiguration::addServer) may
        // take extensions that had none
        if (const auto added = LspConfiguration::addedServerCount();
            added != _addedServers) {
            _addedServers = added;
            _unsupportedExtensions.clear();
        }
        for (auto &ext : _unsupportedExtensions) {
            if (path.extension() == ext) {
                return nullptr;
            }
        }

        for (auto &instance : _instances) {
            if (instance->config.isFileSupported(path)) {
                return instance.get();
            }
        }

        return createInstance(path);
    }

private:
    [[nodiscard]] Instance *createInstance(std::filesystem::path path);

    void bufferEvent(BufferEvent &event);

    void handleSemanticsTokens(std::shared_ptr<Buffer> buffer,
                               const std::vector<long> &,
                               const std::vector<std::string> &tokenTypes);

    CoreEnvironment *_core = nullptr;

    std::unordered_map<std::string, long> _bufferVersions;
    /// Per file: the timer that asks for its semantic tokens
    std::unordered_map<std::string, size_t> _semanticTimers;
    /// The files coloured by semantic tokens (hasSemanticColours)
    std::unordered_set<std::string> _semanticColoured;
    /// Gone with the plugin, for the timers' callbacks
    std::shared_ptr<int> _alive = std::make_shared<int>();
    /// Who chose the last code action with a command: the server's
    /// workspace/applyEdit for it is made as that user (with the files that
    /// user may change)
    std::weak_ptr<IEnvironment> _actionEnv;

    void requestSemanticsToken(std::shared_ptr<Buffer> buffer,
                               Instance &instance);

    [[nodiscard]] Instance *instance(std::filesystem::path path) const {
        for (auto &instance : _instances) {
            if (instance->config.isFileSupported(path)) {
                return instance.get();
            }
        }
        return nullptr;
    }

    std::vector<std::unique_ptr<Instance>> _instances;
    std::vector<std::filesystem::path> _unsupportedExtensions;
    /// LspConfiguration::addedServerCount() when _unsupportedExtensions was
    /// last cleared
    size_t _addedServers = 0;
    /// Commands of servers that failed to start.
    std::vector<std::string> _failedCommands;
};

class LspComplete : public ICompletionSource {
public:
    explicit LspComplete(std::shared_ptr<LspPlugin> lsp)
        : _lsp(std::move(lsp)) {}

    void list(std::shared_ptr<IEnvironment>, CompleteCallbackT) override;
    bool shouldComplete(std::shared_ptr<IEnvironment> env) override;
    std::string triggerCharacters(std::shared_ptr<IEnvironment> env) override;
    int priority() override {
        return 100;
    }

    std::shared_ptr<LspPlugin> _lsp;
};

class LspNavigation : public INavigation {
public:
    explicit LspNavigation(std::shared_ptr<LspPlugin> lsp)
        : _lsp(std::move(lsp)) {}

    /// Goto symbol,
    /// @return true if symbol was found
    bool gotoSymbol(std::shared_ptr<IEnvironment> env) override;

    /// textDocument/references, shown as results.
    bool findReferences(std::shared_ptr<IEnvironment> env) override;

    std::shared_ptr<LspPlugin> _lsp;
};

class LspHighlight : public IHighlight {
public:
    explicit LspHighlight(std::shared_ptr<LspPlugin> lsp)
        : _lsp(std::move(lsp)) {}

    bool highlight(Buffer &) override;
    int priority() override {
        return 100;
    }

private:
    std::shared_ptr<LspPlugin> _lsp;
};

class LspRename : public IRename {
public:
    bool doesSupportPrepapre() override;

    bool prepare(std::shared_ptr<IEnvironment> env,
                 std::function<void(PrepareCallbackArgs)>) override;

    /// If the current buffer is a operation buffer
    /// Use the contents to perform a rename
    bool rename(std::shared_ptr<IEnvironment>,
                RenameArgs,
                std::function<void(const Changes &)> callback) override;

    int priority() const override {
        return 100;
    }

    explicit LspRename(std::shared_ptr<LspPlugin> lsp)
        : _lsp(std::move(lsp)) {}

private:
    std::shared_ptr<LspPlugin> _lsp;
};
