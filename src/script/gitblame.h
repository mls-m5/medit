#pragma once

#include "core/icommandrunner.h"
#include "script/ienvironment.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Buffer;

/// Who last changed a line, from `git blame`.
struct BlameLine {
    std::string hash;
    std::string author;
    long long time = 0;  ///< Seconds since 1970
    int timeZone = 0;    ///< The author's, in minutes east of UTC
    std::string summary; ///< The commit message's first line

    /// A line that is changed but not committed (git's zero hash).
    bool isCommitted() const;

    bool operator==(const BlameLine &) const = default;
};

/// The lines of `git blame --porcelain`, one for each line of the file.
std::vector<BlameLine> parseBlame(std::string_view porcelain);

/// The blame of `file` as it is on disk (run git: on the job thread).
/// Nothing outside a repository or for a file Git does not know.
std::vector<BlameLine> gitBlame(ICommandRunner &runner,
                                const std::filesystem::path &file);

/// "Author, 2026-11-20: summary" for the status line.
std::string formatBlame(const BlameLine &line);

/// The blame of `line` of `buffer` once it is known, for the status line.
/// The first time, and after the buffer is saved or the file changes, git
/// blame runs on the job thread and the window is redrawn when it is done.
/// Nothing while the buffer has unsaved changes (the lines would not match).
std::optional<BlameLine> blameForLine(std::shared_ptr<IEnvironment> env,
                                      Buffer &buffer,
                                      size_t line);

/// Forgets the blame of open files that `changed` concerns: the file
/// itself, or anything in a repository's .git (a commit, a checkout).
void forgetBlameFor(const std::filesystem::path &changed);

/// `text` cut to at most `room` characters, ending with … if it was cut;
/// nothing if `room` is less than `least`.
std::optional<std::string> fitStatusText(const std::string &text,
                                         size_t room,
                                         size_t least = 20);
