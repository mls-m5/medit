#pragma once

#include "core/icommandrunner.h"
#include "files/gitstatus.h"
#include "files/unsavablefile.h"
#include "script/ienvironment.h"
#include "text/fstring.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

/// The command that shows how one file differs from HEAD, staged and unstaged
/// changes together. `entry` is the file's line from git status; `hasHead` is
/// false in a repository without commits.
Command gitDiffCommand(const GitStatusEntry &entry,
                       const std::filesystem::path &repositoryRoot,
                       bool hasHead);

/// `git diff --no-index` exits with 1 when the files differ, which is the
/// normal case; only other exit codes are errors.
bool isGitDiffSuccess(const Command &command, const CommandResult &result);

/// Diff output with colors for added, removed and header lines.
FString formatGitDiff(std::string_view diff);

/// The file of a diff view: read-only, and knows the file it shows, so that
/// the view can follow it (see refreshGitDiffs).
class GitDiffFile : public UnsavableFile {
public:
    GitDiffFile(std::string title,
                std::filesystem::path file,
                std::filesystem::path repository)
        : UnsavableFile{std::move(title)}
        , _file{std::move(file)}
        , _repository{std::move(repository)} {}

    const std::filesystem::path &file() const {
        return _file;
    }
    const std::filesystem::path &repository() const {
        return _repository;
    }

    /// A diff is being made, and whether another is wanted after it.
    bool refreshing = false;
    bool again = false;

private:
    std::filesystem::path _file;
    std::filesystem::path _repository;
};

/// `path` with symlinks resolved as far as it exists, or as it is if that
/// fails. Never throws: a file can go away meanwhile (.git/index.lock).
std::filesystem::path canonicalPath(const std::filesystem::path &path);

/// The line in the file (0-based, the new version) that line `line` of the
/// diff text `diff` shows: a context or added line itself, a removed line
/// where it was, a hunk header its first line. 0 above the first hunk.
size_t gitDiffFileLine(std::string_view diff, size_t line);

/// The diff of `file` from HEAD, staged and unstaged changes together.
struct GitDiff {
    std::filesystem::path repository; ///< Empty outside a repository
    std::string relative;             ///< `file` in the repository
    bool changed = false;             ///< False: no changes, or an error
    std::string diff;                 ///< The diff text when changed
    std::string error;                ///< Why there is no diff, if not clean
};

/// Runs git for the diff of `file`: call it on the job thread where it can
/// wait.
GitDiff gitDiffOf(ICommandRunner &runner, const std::filesystem::path &file);

/// Opens the diff of `file` in the current editor, in a buffer that cannot be
/// saved, when git has made it on the job thread. It follows the file: see
/// refreshGitDiffs.
void showGitDiff(std::shared_ptr<IEnvironment> env,
                 const std::filesystem::path &file);

/// Makes the diff again, on the job thread, for the open diff views that
/// `changed` concerns: the file itself, or the repository's index or HEAD.
/// The cursors stay on their lines.
void refreshGitDiffs(std::shared_ptr<IEnvironment> env,
                     const std::filesystem::path &changed);

/// Opens `text` in the current editor in a buffer named `title` that cannot
/// be saved, reusing the one already open with that title. `makeFile` makes
/// the file of a new buffer; by default an UnsavableFile.
void showReadOnly(std::shared_ptr<IEnvironment> env,
                  const std::string &title,
                  FString text,
                  const std::function<std::unique_ptr<IFile>()> &makeFile = {});

/// Opens `diff` (unified diff text) in the current editor, colored, in a
/// buffer named `title` that cannot be saved.
void showDiff(std::shared_ptr<IEnvironment> env,
              const std::string &title,
              std::string_view diff);

/// Shows how the current buffer differs from its file on disk.
void showDiffWithDisk(std::shared_ptr<IEnvironment> env);
