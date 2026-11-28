#pragma once

#include "core/icommandrunner.h"
#include "files/gitstatus.h"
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

/// Opens the diff of `file` in the current editor, in a buffer that cannot be
/// saved.
void showGitDiff(std::shared_ptr<IEnvironment> env,
                 const std::filesystem::path &file);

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
