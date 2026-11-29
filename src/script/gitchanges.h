#pragma once

#include "core/icommandrunner.h"
#include "script/ienvironment.h"
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

/// A line that differs from HEAD, for the sign column.
struct LineChange {
    enum Kind {
        Added,
        Modified,
        Removed, ///< Lines removed before `line`
    };
    Kind kind = Added;
    size_t line = 0; ///< From 0

    bool operator==(const LineChange &) const = default;
};

/// The changed lines in the output of `git diff -U0` for one file.
std::vector<LineChange> parseLineChanges(std::string_view diff);

/// The lines of `file` that differ from HEAD (run git: on the job thread).
/// Nothing outside a repository or for a file Git does not know.
std::vector<LineChange> gitLineChanges(ICommandRunner &runner,
                                       const std::filesystem::path &file);

/// Shows the lines of the open buffer of `path` that differ from HEAD as
/// annotations (+ ~ -), made on the job thread.
void refreshLineChanges(std::shared_ptr<IEnvironment> env,
                        const std::filesystem::path &path);

/// refreshLineChanges for the open buffers that `changed` concerns: the
/// file itself, or a repository's index or HEAD (a commit, a checkout).
void refreshLineChangesFor(std::shared_ptr<IEnvironment> env,
                           const std::filesystem::path &changed);
