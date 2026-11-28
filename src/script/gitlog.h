#pragma once

#include "core/icommandrunner.h"
#include "files/unsavablefile.h"
#include "navigation/inavigation.h"
#include "script/ienvironment.h"
#include "text/fstring.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

/// The file of a git log view: read-only, and knows the repository the
/// commits belong to.
class GitLogFile : public UnsavableFile {
public:
    GitLogFile(std::string title, std::filesystem::path repository)
        : UnsavableFile{std::move(title)}
        , _repository{std::move(repository)} {}

    const std::filesystem::path &repository() const {
        return _repository;
    }

private:
    std::filesystem::path _repository;
};

/// `git log --graph` for the repository at `repository`, or only for the
/// commits that changed `file` (relative to the repository) if it is given.
/// The fields of each commit line are separated by '\x1f', see formatGitLog.
Command gitLogCommand(const std::filesystem::path &repository,
                      const std::filesystem::path &file = {});

/// The output of gitLogCommand as aligned, colored lines: the graph, the
/// short hash, the date, the author, the branches and tags and the subject.
FString formatGitLog(std::string_view output);

/// The commit hash on a line of a formatted git log, or nothing on lines with
/// only the graph.
std::optional<std::string> gitLogCommit(FStringView line);

/// Opens the log of the project's repository in the current editor, or with
/// `forCurrentFile` only the commits that changed the current file.
void showGitLog(std::shared_ptr<IEnvironment> env, bool forCurrentFile);

/// Opens `git show` of `commit` in the current editor.
void showGitCommit(std::shared_ptr<IEnvironment> env,
                   const std::filesystem::path &repository,
                   const std::string &commit);

/// Enter or goto definition on a commit in a git log view shows the commit.
class GitLogNavigation : public INavigation {
public:
    bool gotoSymbol(std::shared_ptr<IEnvironment> env) override;
};
