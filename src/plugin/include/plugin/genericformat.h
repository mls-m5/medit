#pragma once

#include "core/icommandrunner.h"
#include "syntax/iformat.h"
#include <filesystem>
#include <optional>
#include <string>

// Format file with a installed command line tool
class GenericFormat : public IFormat {
public:
    explicit GenericFormat(ICommandRunner &runner)
        : _runner{runner} {}

    //! @see IFormat
    bool format(Editor &) override;

    /// The command that formats text of the file type at `path` (absolute):
    /// the text on stdin, the formatted text on stdout. It runs in the file's
    /// directory, where tools look for their settings. Nothing if no
    /// installed tool handles it.
    static std::optional<Command> formatCommand(
        const std::filesystem::path &path);

    /// Whether `exitCode` from `command` means the text was formatted (tidy
    /// exits with 1 for warnings).
    static bool isSuccess(const Command &command, int exitCode);

    /// `text` formatted as the file at `path`, or nothing (with the tool's
    /// messages in `errors`) if it failed. An empty result for a text that is
    /// not empty counts as failed, so a broken tool never empties a buffer.
    std::optional<std::string> formatText(const std::filesystem::path &path,
                                          const std::string &text,
                                          std::string &errors);

private:
    ICommandRunner &_runner;
};
