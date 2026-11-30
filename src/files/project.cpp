
#include "project.h"
#include "core/ijobqueue.h"
#include "core/itimer.h"
#include "core/meditlog.h"
#include "files/config.h"
#include "files/extensions.h"
#include "files/ifilesystem.h"
#include "files/projectsettings.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string_view>
#include <unordered_map>

Project::Project(std::filesystem::path projectPath,
                 IFileSystem &fileSystem,
                 ICommandRunner &runner,
                 IJobQueue &jobQueue,
                 IJobQueue &guiQueue,
                 ITimer &timer)
    : _fileSystem{&fileSystem}
    , _runner{&runner}
    , _source{createGitSource(runner, fileSystem)}
    , _tv{"Project"}
    , _jobQueue{&jobQueue}
    , _guiQueue{&guiQueue}
    , _timer{&timer}
    , _runTargets{std::make_unique<RunTargets>(runner, jobQueue, guiQueue)} {
    auto projectFile = ProjectSettings::findProject(projectPath, true);
    _settings.load(projectFile);
    chooseSources();
    _watcher = createFileWatcher(
        [gui = _guiQueue, alive = std::weak_ptr{_alive}, this](auto &path) {
            gui->addTask([alive, this, path] {
                if (!alive.expired()) {
                    fileChanged(path);
                }
            });
        });
}

Project::~Project() {
    stopWatching();
}

void Project::stopWatching() {
    if (_watcher) {
        _watcher->stop();
    }
    if (_pendingRefresh) {
        _timer->cancel(_pendingRefresh);
        _pendingRefresh = 0;
    }
}

void Project::fileChanged(const std::filesystem::path &path) {
    _tv();
    {
        std::erase_if(_changeSubscribers, [](auto &s) { return s.expired(); });
        // A copy: a callback may subscribe or unsubscribe.
        auto subscribers = _changeSubscribers;
        for (auto &weak : subscribers) {
            if (auto callback = weak.lock()) {
                (*callback)(path);
            }
        }
    }
    // In the global settings' directory (also the project list, pipes, ...)
    // only the settings change anything here.
    if (auto global = globalSettingsPath();
        !global.empty() && path.parent_path() == global.parent_path() &&
        path != global) {
        return;
    }
    const auto gitDirectory = _settings.root / ".git";
    if (path.parent_path() == gitDirectory && path.filename() != "index" &&
        path.filename() != "HEAD") {
        return; // Git's other files do not change the file list.
    }
    // Debounce: a checkout or a build touches many files at once.
    using namespace std::chrono_literals;
    if (_pendingRefresh) {
        _timer->cancel(_pendingRefresh);
    }
    _pendingRefresh = _timer->setTimeout(
        200ms, [gui = _guiQueue, alive = std::weak_ptr{_alive}, this] {
            gui->addTask([alive, this] {
                if (!alive.expired()) {
                    _pendingRefresh = 0;
                    refresh();
                }
            });
        });
}

void Project::watchFiles() {
    _tv();
    auto directories = std::set<std::filesystem::path>{};
    // The global settings, read with the project's (see
    // ProjectSettings::load).
    if (auto global = globalSettingsPath();
        !global.empty() &&
        _fileSystem->stat(global.parent_path()).isDirectory) {
        directories.insert(global.parent_path());
    }
    const auto &root = _files.root;
    if (!root.empty()) {
        directories.insert(root);
        if (_fileSystem->stat(root / ".git").isDirectory) {
            directories.insert(root / ".git");
        }
    }
    // Closest to the root first, when there are too many.
    auto candidates = std::vector<std::filesystem::path>{};
    // The directories of the files, and those the source asks for (the
    // changed source lists only some files).
    auto starts = _files.directories;
    for (auto &file : _files.files) {
        starts.push_back(file.parent_path());
    }
    for (auto &start : starts) {
        for (auto dir = start;
             !root.empty() && dir != root && dir.has_relative_path() &&
             dir.native().starts_with(root.native());
             dir = dir.parent_path()) {
            if (!directories.contains(dir)) {
                candidates.push_back(dir);
            }
        }
    }
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()),
                     candidates.end());
    std::stable_sort(
        candidates.begin(), candidates.end(), [](auto &a, auto &b) {
            return std::distance(a.begin(), a.end()) <
                   std::distance(b.begin(), b.end());
        });
    for (auto &dir : candidates) {
        if (directories.size() >= maxWatchedDirectories) {
            break;
        }
        directories.insert(dir);
    }

    for (auto &dir : _watched) {
        if (!directories.contains(dir)) {
            _watcher->unwatch(dir);
        }
    }
    for (auto &dir : directories) {
        if (!_watched.contains(dir)) {
            _watcher->watch(dir);
        }
    }
    _watched = std::move(directories);
}

void Project::refreshRunTargets() {
    _tv();
    auto error = std::string{};
    auto vars = _settings.vars();
    _runTargetsFor = {vars.expandPath("${BUILD_DIR}", _settings.root, error),
                      vars.value("BUILD_TYPE", error)};
    _runTargets->refresh(_runTargetsFor.first, _runTargetsFor.second);
}

const RunTarget *Project::currentTarget() const {
    return _currentTarget.empty() ? nullptr : _runTargets->find(_currentTarget);
}

std::string Project::selectTarget(const std::string &id) {
    _tv();
    auto error = ProjectSettings::storeState(_settings.root, "target", id);
    if (error.empty()) {
        _currentTarget = id;
    }
    return error;
}

std::string Project::selectConfiguration(const std::string &name) {
    _tv();
    auto error = ProjectSettings::storeState(
        _settings.root, "configuration", name == "default" ? "" : name);
    if (!error.empty()) {
        return error;
    }
    refresh();
    return {};
}

void Project::listAllFiles(FileSource *allSource,
                           const std::filesystem::path &root,
                           size_t limit,
                           const std::filesystem::path &projectFile,
                           ProjectFiles &files) {
    if (!allSource) {
        return;
    }
    auto all = allSource->list(root, limit);
    finishProjectFiles(all, projectFile);
    files.allFiles = std::move(all.files);
}

void Project::refreshNow() {
    _tv();
    loadProjectFile();
    auto files = _source->list(_settings.root, _fileLimit);
    finishProjectFiles(files, alwaysListed());
    listAllFiles(_allSource.get(),
                 _settings.root,
                 _fileLimit,
                 _settings.settingsPath,
                 files);
    apply(std::move(files));
}

void Project::refresh() {
    _tv();
    if (_refreshing) {
        _refreshPending = true;
        return;
    }
    _refreshing = true;
    loadProjectFile();
    _jobQueue->addTask([source = _source,
                        allSource = _allSource,
                        projectFile = _settings.settingsPath,
                        generation = _sourceGeneration,
                        root = _settings.root,
                        settingsPath = alwaysListed(),
                        limit = _fileLimit,
                        gui = _guiQueue,
                        alive = std::weak_ptr{_alive},
                        this] {
        auto files = source->list(root, limit);
        finishProjectFiles(files, settingsPath);
        listAllFiles(allSource.get(), root, limit, projectFile, files);
        gui->addTask(
            [files = std::move(files), alive, generation, this]() mutable {
                if (alive.expired()) {
                    return;
                }
                _refreshing = false;
                if (generation == _sourceGeneration) {
                    apply(std::move(files));
                }
                if (_refreshPending) {
                    _refreshPending = false;
                    refresh();
                }
            });
    });
}

std::filesystem::path Project::alwaysListed() const {
    // The changed source lists only files with changes, so that a file
    // drops out of it when its changes are gone.
    if (_sourceKind == FileSourceKind::Changed) {
        return {};
    }
    return _settings.settingsPath;
}

bool Project::chooseSources() {
    _tv();
    const auto base = _settings.projectFiles == "all"
                          ? FileSourceKind::Directory
                          : FileSourceKind::Git;
    const auto kind = _showChanges ? FileSourceKind::Changed : base;
    if (kind == _sourceKind && base == _baseKind && _source) {
        return false;
    }
    auto createBase = [&]() -> std::shared_ptr<FileSource> {
        if (base == FileSourceKind::Directory) {
            return createDirectorySource(*_fileSystem);
        }
        return createGitSource(*_runner, *_fileSystem);
    };
    _allSource.reset();
    if (kind == FileSourceKind::Changed) {
        _source = createChangedSource(*_runner, *_fileSystem);
        _allSource = createBase(); // For allFiles(): Ctrl+O and search
    }
    else {
        _source = createBase();
    }
    _sourceKind = kind;
    _baseKind = base;
    ++_sourceGeneration;
    return true;
}

void Project::showChanges(bool value) {
    _tv();
    if (value == _showChanges) {
        return;
    }
    _showChanges = value;
    chooseSources();
    // A listing in flight is dropped when it arrives; this one follows it.
    refresh();
}

std::shared_ptr<void> Project::subscribeToFileChanges(
    std::function<void(const std::filesystem::path &)> callback) {
    _tv();
    auto handle =
        std::make_shared<std::function<void(const std::filesystem::path &)>>(
            std::move(callback));
    _changeSubscribers.push_back(handle);
    return handle;
}

std::shared_ptr<void> Project::subscribeToFiles(
    std::function<void()> callback) {
    _tv();
    auto handle = std::make_shared<std::function<void()>>(std::move(callback));
    _subscribers.push_back(handle);
    return handle;
}

void Project::apply(ProjectFiles files) {
    _tv();
    guessCommands();
    _currentTarget = ProjectSettings::storedState(_settings.root, "target");
    {
        // The run targets follow the build directory.
        auto error = std::string{};
        auto vars = _settings.vars();
        auto now =
            std::pair{vars.expandPath("${BUILD_DIR}", _settings.root, error),
                      vars.value("BUILD_TYPE", error)};
        if (now != _runTargetsFor) {
            refreshRunTargets();
        }
    }
    if (files.fellBack && !_files.fellBack) {
        if (_sourceKind == FileSourceKind::Changed) {
            logStatusMessage("Not a Git repository: no changed files");
        }
        else {
            logStatusMessage("Not a Git repository: listing all files in ",
                             files.root.string());
        }
    }
    if (files.truncated && !_files.truncated) {
        logStatusMessage("More than ",
                         _fileLimit,
                         " project files: the file list is incomplete");
    }
    // Subscribers also hear about changed settings (an edited .medit.json
    // changes no file list).
    const auto settingsChanged = _settings != _notifiedSettings;
    _notifiedSettings = _settings;
    if (files == _files) {
        if (settingsChanged) {
            notifySubscribers();
        }
        return;
    }
    _files = std::move(files);
    updateExtensions();
    watchFiles();
    notifySubscribers();
}

void Project::notifySubscribers() {

    std::erase_if(_subscribers, [](auto &s) { return s.expired(); });
    // A copy: a callback may subscribe or unsubscribe.
    auto subscribers = _subscribers;
    for (auto &weak : subscribers) {
        if (auto callback = weak.lock()) {
            (*callback)();
        }
    }
}

void Project::updateExtensions() {
    struct PathHash {
        std::size_t operator()(const std::filesystem::path &p) const {
            return std::hash<std::string>{}(p.string());
        }
    };
    auto counts = std::unordered_map<std::filesystem::path, size_t, PathHash>{};
    for (auto &file : _files.files) {
        if (isKnownExtension(file) && file.has_extension()) {
            ++counts[file.extension()];
        }
    }
    _extensions.assign(counts.begin(), counts.end());
    std::sort(_extensions.begin(), _extensions.end(), [](auto &a, auto &b) {
        return a.second > b.second;
    });
}

std::filesystem::path Project::findSwitchHeader(std::filesystem::path path) {
    _tv();
    if (path.empty()) {
        return {};
    }
    auto extension = path.extension();
    if (!isCpp(path)) {
        return {};
    }

    bool isHeader = isCppHeader(path);

    auto stem = path.stem();

    for (auto &file : _files.files) {
        if (file.stem() == stem) {
            if (file == path) {
                continue;
            }
            if (!isCpp(file)) {
                continue;
            }
            if (isHeader && isCppHeader(file)) {
                continue;
            }
            if (!isHeader && isCppSource(file)) {
                continue;
            }
            //! Todo: If more than one select the nearest one
            //            candidates.push_back(file);
            return file;
        }
    }

    return {};
}

Project::ProjectLanguage Project::getProjectLanguage() const {
    return guessProjectLanguage();
}

void Project::loadProjectFile() {
    _tv();

    auto projectFile = _settings.settingsPath;
    if (projectFile.empty()) {
        projectFile = _settings.root / ProjectSettings::projectFileName;
    }
    _settings.load(projectFile);
    chooseSources(); // project_files may have changed.
}

Project::ProjectLanguage Project::guessProjectLanguage() const {
    for (auto &ext : _extensions) {
        auto testFile = std::filesystem::path{"x"};
        testFile.replace_extension(ext.first);
        if (isCpp(testFile) || isC(testFile)) {
            return Cpp;
        }
        if (isGo(testFile)) {
            return Go;
        }
    }
    return Unknown;
}

void Project::guessCommands() {
    _tv();
    if (!_fileSystem->stat(_settings.root / "CMakeLists.txt").exists) {
        return;
    }
    auto guess = [](std::string &command, std::string_view value) {
        if (command.empty()) {
            command = value;
        }
    };
    guess(_settings.configureCommand,
          _settings.presetConfiguration ? ProjectSettings::cmakePresetConfigure
                                        : ProjectSettings::cmakeConfigure);
    guess(_settings.buildCommand, ProjectSettings::cmakeBuild);
    guess(_settings.testCommand, ProjectSettings::cmakeTest);
}
