#pragma once

#include "core/context.h"
#include "core/fifofilelistener.h"
#include "core/icommandrunner.h"
#include "core/logtype.h"
#include "core/meditlog.h"
#include "core/plugins.h"
#include "core/presence.h"
#include "files.h"
#include "files/ifilesystem.h"
#include "files/uniquefile.h"
#include "threadvalidation.h"
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

/// Environment shared with all user of the program/server
class CoreEnvironment {
public:
    CoreEnvironment(ThreadContext &context,
                    std::filesystem::path projectToOpen);
    ~CoreEnvironment();

    CoreEnvironment(const CoreEnvironment &) = delete;
    CoreEnvironment(CoreEnvironment &&) = delete;
    CoreEnvironment &operator=(const CoreEnvironment &) = delete;
    CoreEnvironment &operator=(CoreEnvironment &&) = delete;

    ThreadContext &context();

    Plugins &plugins();

    Files &files();

    IDebugger *debugger();

    /// The users' windows, for the others to show where they are. The GUI
    /// thread only.
    void presence(Presence presence) {
        _presences[presence.user] = std::move(presence);
    }
    void removePresence(size_t user) {
        _presences.erase(user);
    }
    const std::map<size_t, Presence> &presences() const {
        return _presences;
    }
    /// `user` moved or changed something: the others draw again
    void presenceChanged(size_t user) {
        for (auto &[id, other] : _presences) {
            if (id != user && other.redraw) {
                other.redraw();
            }
        }
    }

    /// The lounge: one buffer in memory where everyone connecting to a
    /// shared session lands (made the first time it is asked for)
    std::shared_ptr<Buffer> lounge();
    /// The lounge if it has been made, else null
    std::shared_ptr<Buffer> existingLounge() const {
        return _lounge.lock();
    }

    /// Sharing this session, where possible; null otherwise
    class ISharing *sharing() const {
        return _sharing;
    }
    void sharing(class ISharing *sharing) {
        _sharing = sharing;
    }

    Project &project();

    /// Runs external programs without a shell; see ICommandRunner.
    ICommandRunner &commandRunner();

    /// All file access goes through this.
    IFileSystem &fileSystem() {
        return *_fileSystem;
    }

    /// fileSystem() kept to `roots` (RestrictedFileSystem), for the guests
    /// of a shared session. One for each set of roots, kept as long as the
    /// core, as the buffers opened through it keep it. The GUI thread only.
    IFileSystem &restrictedFileSystem(
        std::vector<std::filesystem::path> roots,
        std::vector<std::filesystem::path> denied = {});

    /// Every log message for the windows (each routes it to its console's
    /// tabs, its status line), until unsubscribeToConsoleCallback(ref)
    void subscribeToLogCallback(std::function<void(const LogMessage &)> f,
                                void *ref);

    void unsubscribeToConsoleCallback(void *ref);

    /// To every window, as a message on the editor channel (or `channel`)
    void printToAllLogs(LogType, std::string text);
    void printToAllLogs(const LogMessage &message);

private:
    class ISharing *_sharing = nullptr;
    std::map<size_t, Presence> _presences;
    std::weak_ptr<Buffer> _lounge;
    std::map<std::pair<std::vector<std::filesystem::path>,
                       std::vector<std::filesystem::path>>,
             std::unique_ptr<IFileSystem>>
        _restrictedFileSystems;

    ThreadContext *_context =
        nullptr; // TODO: Handle lifetime of CoreEnvironment better
    // Before the plugins, which may keep a reference to it.
    std::unique_ptr<ICommandRunner> _commandRunner = createCommandRunner();
    IFileSystem *_fileSystem = &localFileSystem();
    Plugins _plugins;
    Files _files{*this};

    std::unique_ptr<Project> _project;

    ThreadValidation _tv{"core thread (gui thread)"};

    /// Move this out in the future and when there is more terminals that is
    /// handled this way
    UniqueFile _consoleTtyPath;
    UniqueFile _errorTtyPath;
    FifoFileListener _consoleInFile;
    FifoFileListener _errorInFile;
    std::mutex _consoleMutex;
    std::vector<std::pair<std::function<void(const LogMessage &)>, void *>>
        _consoleCallback; ///< Behind _consoleMutex
};
