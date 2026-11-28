#include "script/gitlog.h"
#include "core/coreenvironment.h"
#include "core/files.h"
#include "core/meditlog.h"
#include "files/project.h"
#include "script/gitdiff.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "views/editor.h"
#include <string>
#include <vector>

namespace git_log {

constexpr auto separator = '\x1f';

std::string trimNewline(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

bool isHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

bool isGraph(Utf8Char c) {
    for (auto g : {'*', '|', '/', '\\', '_', '-', '.', ' '}) {
        if (c == g) {
            return true;
        }
    }
    return false;
}

/// The top level of the repository containing `directory`, or nothing.
std::optional<std::filesystem::path> repositoryOf(
    ICommandRunner &runner, const std::filesystem::path &directory) {
    const auto result =
        runner.run({{"git", "rev-parse", "--show-toplevel"}, directory});
    if (result.exitCode) {
        return std::nullopt;
    }
    return std::filesystem::path{trimNewline(result.output)};
}

} // namespace git_log

using namespace git_log;

Command gitLogCommand(const std::filesystem::path &repository,
                      const std::filesystem::path &file) {
    auto arguments = std::vector<std::string>{
        "git",
        "log",
        "--graph",
        "--no-color",
        "--date=short",
        // Separated fields, so that the subject can contain anything.
        "--format=%x1f%h%x1f%ad%x1f%an%x1f%D%x1f%s",
    };
    if (!file.empty()) {
        // One file's history: across renames, without the graph, which
        // would show unrelated merges.
        arguments.erase(arguments.begin() + 2);
        arguments.insert(arguments.end(), {"--follow", "--", file.string()});
    }
    return Command{std::move(arguments), repository};
}

FString formatGitLog(std::string_view output) {
    auto lines = std::vector<FString>{};
    while (!output.empty()) {
        const auto end = output.find('\n');
        auto line = output.substr(0, end);
        output.remove_prefix(end == std::string_view::npos ? output.size()
                                                           : end + 1);

        const auto start = line.find(separator);
        auto formatted = FString{line.substr(0, std::min(start, line.size())),
                                 Palette::comment};
        if (start == std::string_view::npos) {
            lines.push_back(std::move(formatted)); // Only the graph.
            continue;
        }
        line.remove_prefix(start + 1);

        auto fields = std::vector<std::string_view>{};
        for (int i = 0; i < 4; ++i) {
            const auto next = line.find(separator);
            fields.push_back(line.substr(0, next));
            line.remove_prefix(next == std::string_view::npos ? line.size()
                                                              : next + 1);
        }
        fields.push_back(line); // The subject, with any separators in it.

        formatted += FString{fields.at(0), Palette::statement};
        formatted += FString{" "};
        formatted += FString{fields.at(1), Palette::comment};
        formatted += FString{" "};
        formatted += FString{fields.at(2), Palette::identifier};
        formatted += FString{" "};
        if (!fields.at(3).empty()) {
            formatted +=
                FString{"(" + std::string{fields.at(3)} + ")", Palette::string};
            formatted += FString{" "};
        }
        formatted += FString{fields.at(4)};
        lines.push_back(std::move(formatted));
    }
    while (!lines.empty() && lines.back().empty()) {
        lines.pop_back();
    }
    return FString::join(lines);
}

std::optional<std::string> gitLogCommit(FStringView line) {
    size_t i = 0;
    while (i < line.size() && isGraph(line.at(i).c)) {
        ++i;
    }
    auto hash = std::string{};
    for (; i < line.size(); ++i) {
        const auto c = line.at(i).c;
        if (c.size() != 1 || !isHex(c.front())) {
            break;
        }
        hash += c.front();
    }
    const auto ends = i == line.size() || line.at(i).c == ' ';
    if (hash.size() < 4 || !ends) {
        return std::nullopt;
    }
    return hash;
}

void showGitLog(std::shared_ptr<IEnvironment> env, bool forCurrentFile) {
    auto &runner = env->core().commandRunner();
    auto directory = env->project().settings().root;
    auto file = std::filesystem::path{};
    if (forCurrentFile) {
        auto *current = env->editor().file();
        if (!current || current->isReadOnly()) {
            env->statusMessage({"The current buffer has no file"});
            return;
        }
        file = std::filesystem::weakly_canonical(current->path());
        directory = file.parent_path();
    }
    if (directory.empty()) {
        directory = std::filesystem::current_path();
    }

    const auto repository = repositoryOf(runner, directory);
    if (!repository) {
        env->statusMessage({"Not in a git repository"});
        return;
    }
    if (!file.empty()) {
        file = file.lexically_relative(*repository);
    }

    const auto command = gitLogCommand(*repository, file);
    const auto result = runner.run(command);
    if (result.exitCode) {
        logError("git log failed: ", result.errors);
        env->statusMessage({"git log failed, see the console"});
        return;
    }

    const auto title =
        file.empty() ? std::string{"git log"} : "git log " + file.string();
    showReadOnly(env, title, formatGitLog(result.output), [&] {
        return std::make_unique<GitLogFile>(title, *repository);
    });
}

void showGitCommit(std::shared_ptr<IEnvironment> env,
                   const std::filesystem::path &repository,
                   const std::string &commit) {
    const auto result = env->core().commandRunner().run({{"git",
                                                          "show",
                                                          "--no-color",
                                                          "--no-ext-diff",
                                                          "--format=fuller",
                                                          commit,
                                                          "--"},
                                                         repository});
    if (result.exitCode) {
        logError("git show failed: ", result.errors);
        env->statusMessage({"git show failed, see the console"});
        return;
    }
    showDiff(env, "git show " + commit, result.output);
}

bool GitLogNavigation::gotoSymbol(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();
    auto *file = dynamic_cast<GitLogFile *>(editor.file());
    if (!file) {
        return false;
    }
    const auto y = editor.cursor().y();
    const auto commit = gitLogCommit(editor.buffer().lineAt(y));
    if (!commit) {
        return false;
    }
    showGitCommit(env, file->repository(), *commit);
    return true;
}
