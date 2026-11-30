#include "coreenvironment.h"
#include "core/fifofile.h"
#include "core/logtype.h"
#include "core/meditlog.h"
#include "files/config.h"
#include "files/memoryfile.h"
#include "files/project.h"
#include "files/restrictedfilesystem.h"
#include "plugin/idebugger.h"
#include "text/buffer.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <ostream>
#include <string_view>

CoreEnvironment::CoreEnvironment(ThreadContext &context,
                                 std::filesystem::path projectPath)
    : _context{&context}
    , _project{std::make_unique<Project>(projectPath,
                                         fileSystem(),
                                         commandRunner(),
                                         context.jobQueue(),
                                         context.guiQueue(),
                                         context.timer())}
    , _consoleTtyPath{createFifo(standardConsoleTtyPipePath())}
    , _errorTtyPath{createFifo(standardErrorTtyPipePath())}
    , _consoleInFile{_consoleTtyPath,
                     [this](std::string data) {
                         printToAllLogs(LogType::Info, data);
                     }}
    , _errorInFile{_errorTtyPath, [this](std::string data) {
                       printToAllLogs(LogType::Error, data);
                   }} {
    cleanUpOldLocalPipes();

    std::ofstream{_consoleTtyPath.path()}
        << std::endl; // Prevent the listen file from waiting

    _project->refreshNow();

    subscribeToLog(
        [this](const LogMessage &message) { printToAllLogs(message); });
}

CoreEnvironment::~CoreEnvironment() {
    _consoleCallback = {};
    unsubscribeToLog();
    // The plugins first: they use the files (and the project), which are
    // destroyed before them as members.
    _plugins.clear();
}

ICommandRunner &CoreEnvironment::commandRunner() {
    return *_commandRunner;
}

IDebugger *CoreEnvironment::debugger() {
    auto &debuggers = _plugins.get<IDebugger>();

    if (debuggers.empty()) {
        return nullptr;
    }

    auto lang = _project->projectExtension();

    for (auto &debugger : debuggers) {
        if (debugger->doesSupport(lang)) {
            return debugger.get();
        }
    }

    return {};
}

IFileSystem &CoreEnvironment::restrictedFileSystem(
    std::vector<std::filesystem::path> roots,
    std::vector<std::filesystem::path> denied) {
    auto &fileSystem = _restrictedFileSystems[{roots, denied}];
    if (!fileSystem) {
        fileSystem = std::make_unique<RestrictedFileSystem>(
            *_fileSystem, std::move(roots), std::move(denied));
    }
    return *fileSystem;
}

std::shared_ptr<Buffer> CoreEnvironment::lounge() {
    if (auto lounge = _lounge.lock()) {
        return lounge;
    }
    auto lounge = _files.create();
    lounge->assignFile(std::make_unique<MemoryFile>("lounge"));
    _lounge = lounge;
    return lounge;
}

Project &CoreEnvironment::project() {
    return *_project;
}

void CoreEnvironment::subscribeToLogCallback(
    std::function<void(const LogMessage &)> f, void *ref) {
    auto lock = std::lock_guard{_consoleMutex};
    _consoleCallback.push_back({f, ref});
}

void CoreEnvironment::unsubscribeToConsoleCallback(void *ref) {
    auto lock = std::lock_guard{_consoleMutex};
    auto it = std::remove_if(_consoleCallback.begin(),
                             _consoleCallback.end(),
                             [ref](auto &&a) { return a.second == ref; });

    _consoleCallback.erase(it, _consoleCallback.end());
}

void CoreEnvironment::printToAllLogs(LogType type, std::string text) {
    printToAllLogs(LogMessage{
        .channel =
            std::string{type == LogType::StatusMessage ? Channel::status
                                                       : Channel::editor},
        .level = type == LogType::Error ? LogLevel::error : LogLevel::info,
        .text = std::move(text)});
}

void CoreEnvironment::printToAllLogs(const LogMessage &message) {
    // Logged from any thread (a language server's, the network's) while a
    // window may be leaving: a copy, taken under the lock
    auto callbacks = decltype(_consoleCallback){};
    {
        auto lock = std::lock_guard{_consoleMutex};
        callbacks = _consoleCallback;
    }
    for (auto &cb : callbacks) {
        if (cb.first) {
            cb.first(message);
        }
    }
}

Files &CoreEnvironment::files() {
    return _files;
}

Plugins &CoreEnvironment::plugins() {
    return _plugins;
}

ThreadContext &CoreEnvironment::context() {
    return *_context;
}
