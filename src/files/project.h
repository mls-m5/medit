#pragma once

#include "core/ijobqueue.h"
#include "core/threadvalidation.h"
#include "files/filesource.h"
#include "files/filewatcher.h"
#include "files/runtargets.h"
#include "meditfwd.h"
#include "projectsettings.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

class IFileSystem;
class ICommandRunner;
class ITimer;

/// Where the project's file list comes from.
enum class FileSourceKind {
    Git,       // The files Git knows about (the default)
    Changed,   // The files changed in Git
    Directory, // All files with known extensions in the directory
};

class Project {
public:
    enum ProjectLanguage {
        Cpp,
        Go,
        Unknown,
    };

    /// At most this many files are listed, so a huge directory cannot hang
    /// the editor.
    static constexpr size_t defaultFileLimit = 100000;

    /// Lists the files Git knows about (see createGitSource), or the
    /// directory outside a repository.
    ///
    /// The list is refreshed when the watched directories change (see
    /// watchFiles), shortly after the last change in a burst.
    Project(std::filesystem::path projectFile,
            IFileSystem &fileSystem,
            ICommandRunner &runner,
            IJobQueue &jobQueue,
            IJobQueue &guiQueue,
            ITimer &timer);
    ~Project();

    /// Lists the files now, on this thread (at startup).
    void refreshNow();

    /// Lists the files on the job thread and swaps them in on the GUI thread.
    /// Calls while one runs are coalesced into one more.
    void refresh();

    /// `callback` runs on the GUI thread whenever the file list changed. The
    /// subscription lasts as long as the returned handle.
    [[nodiscard]] std::shared_ptr<void> subscribeToFiles(
        std::function<void()> callback);

    /// `callback` runs on the GUI thread with each path in the watched
    /// directories that may have changed on disk, for example a saved file
    /// (also .git/index). Hints: a path may come more than once. The
    /// subscription lasts as long as the returned handle.
    [[nodiscard]] std::shared_ptr<void> subscribeToFileChanges(
        std::function<void(const std::filesystem::path &)> callback);

    /// Used by the next refresh.
    void fileLimit(size_t limit) {
        _fileLimit = limit;
    }

    /// At most this many directories are watched (inotify has a per-user
    /// limit); beyond that, changes are noticed at the next refresh.
    static constexpr size_t maxWatchedDirectories = 2000;

    /// The directories watched for changes to the file list.
    const std::set<std::filesystem::path> &watchedDirectories() const {
        return _watched;
    }

    /// Stops watching for changes. Called before the job queues stop, since
    /// the watcher posts to them.
    void stopWatching();

    /// The file tree's view: only the files changed in Git (opening one
    /// shows its diff), or (false, at every start) the project's files.
    /// Ctrl+O and find in project see all of the project's files either way
    /// (allFiles). Refreshes the list.
    void showChanges(bool value);
    bool showsChanges() const {
        return _showChanges;
    }
    /// Where files() comes from now: Changed while showsChanges, else the
    /// project's own (the setting project_files: Git, or Directory).
    FileSourceKind sourceKind() const {
        return _sourceKind;
    }

    /// Makes `name` the current configuration, for this user (see
    /// ProjectSettings::storedState), and reads the settings again.
    /// @return An error message, or empty.
    std::string selectConfiguration(const std::string &name);

    /// The tests and executables of the current build directory.
    RunTargets &runTargets() {
        return *_runTargets;
    }
    /// Reads them again, e.g. after a build.
    void refreshRunTargets();

    /// The current run target (F5, run, test_current), chosen per user;
    /// null if none is chosen or it is not there.
    const RunTarget *currentTarget() const;
    /// Makes the target `id` the current one, for this user.
    /// @return An error message, or empty.
    std::string selectTarget(const std::string &id);

    /// The current snapshot.
    const ProjectFiles &projectFiles() const {
        return _files;
    }

    const ProjectSettings &settings() const {
        return _settings;
    }

    const std::vector<std::filesystem::path> &files() const {
        return _files.files;
    }

    /// Every project file, also when files() is only the changed ones: what
    /// the locator opens.
    const std::vector<std::filesystem::path> &allFiles() const {
        return _sourceKind == FileSourceKind::Changed ? _files.allFiles
                                                      : _files.files;
    }

    //! When in a cpp-file find the corresponding .h-file. And vice versa
    //! @return path to file if found or empty path if not found
    std::filesystem::path findSwitchHeader(std::filesystem::path);

    /// Get a list of most common used extensions sorted from most used to last
    /// Used to guess debugger and lsp
    const std::vector<std::pair<std::filesystem::path, size_t>> &extensions()
        const {
        return _extensions;
    }

    std::filesystem::path projectExtension() const {
        switch (getProjectLanguage()) {
        case Cpp:
            return ".cpp";
        case Go:
            return ".go";
        case Unknown:
            return {};
        }
        return {};
    }

    ProjectLanguage getProjectLanguage() const;

    size_t indentWidth() const {
        return 4;
    }

private:
    void loadProjectFile();

    ProjectLanguage guessProjectLanguage() const;

    // Set the current root
    // std::filesystem::path findRoot(std::filesystem::path) const;

    /// The CMake commands (ProjectSettings::cmakeBuild, ...) for those the
    /// project does not set, if it has a CMakeLists.txt.
    void guessCommands();

    /// Lists every file with `allSource` into files.allFiles (any thread);
    /// nothing if it is null.
    static void listAllFiles(FileSource *allSource,
                             const std::filesystem::path &root,
                             size_t limit,
                             const std::filesystem::path &projectFile,
                             ProjectFiles &files);

    /// Takes a new list in (GUI thread).
    void apply(ProjectFiles files);

    void updateExtensions();
    void notifySubscribers();

    /// The settings file, listed whatever the source returns (not for the
    /// changed source).
    std::filesystem::path alwaysListed() const;

    /// Watches the root, the directories with project files and the Git
    /// index and HEAD, for the current snapshot.
    void watchFiles();
    void fileChanged(const std::filesystem::path &path);

    ProjectSettings _settings;
    /// The settings subscribers last heard about.
    ProjectSettings _notifiedSettings;

    IFileSystem *_fileSystem = nullptr;
    ICommandRunner *_runner = nullptr;
    std::shared_ptr<FileSource> _source; // Shared with a running listing
    /// For allFiles() when _source lists only some files; else null.
    std::shared_ptr<FileSource> _allSource;
    FileSourceKind _sourceKind = FileSourceKind::Git;
    /// What the project contains (project_files), whatever the tree shows.
    FileSourceKind _baseKind = FileSourceKind::Git;
    bool _showChanges = false;
    /// The sources for the settings and the tree's view; a listing already
    /// running is dropped when it arrives. @return whether they changed.
    bool chooseSources();
    /// Increases when the source changes, so a listing made with the
    /// previous one is not applied.
    size_t _sourceGeneration = 0;
    ProjectFiles _files;
    size_t _fileLimit = defaultFileLimit;

    bool _refreshing = false;
    bool _refreshPending = false;

    std::vector<std::weak_ptr<std::function<void()>>> _subscribers;
    std::vector<
        std::weak_ptr<std::function<void(const std::filesystem::path &)>>>
        _changeSubscribers;

    std::vector<std::pair<std::filesystem::path, size_t>> _extensions;

    ThreadValidation _tv;

    IJobQueue *_jobQueue = nullptr;
    IJobQueue *_guiQueue = nullptr;
    ITimer *_timer = nullptr;
    size_t _pendingRefresh = 0; // Timer id, 0 if none

    std::set<std::filesystem::path> _watched;

    /// Expires with this object; queued tasks check it before using `this`.
    std::shared_ptr<int> _alive = std::make_shared<int>();

    std::unique_ptr<RunTargets> _runTargets;
    /// The build directory and type the run targets were read for.
    std::pair<std::filesystem::path, std::string> _runTargetsFor;
    std::string _currentTarget; ///< Its id

    /// Last, so that it stops first when the project is destroyed.
    std::unique_ptr<FileWatcher> _watcher;
};
