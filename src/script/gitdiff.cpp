#include "script/gitdiff.h"
#include "core/coreenvironment.h"
#include "core/meditlog.h"
#include "files/file.h"
#include "files/unsavablefile.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/linemerge.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace {

bool hasNoIndex(const Command &command) {
    return std::find(command.arguments.begin(),
                     command.arguments.end(),
                     "--no-index") != command.arguments.end();
}

std::string trimNewline(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

} // namespace

Command gitDiffCommand(const GitStatusEntry &entry,
                       const std::filesystem::path &repositoryRoot,
                       bool hasHead) {
    // Independent of the user's color and external diff settings.
    auto arguments =
        std::vector<std::string>{"git", "diff", "--no-color", "--no-ext-diff"};

    const auto exists = std::filesystem::exists(repositoryRoot / entry.path) &&
                        !entry.isDeleted();
    if (entry.index == '?' || (!hasHead && exists)) {
        // Untracked, or nothing to compare with: the whole file is new.
        arguments.insert(arguments.end(),
                         {"--no-index", "--", "/dev/null", entry.path});
    }
    else if (!hasHead) {
        arguments.insert(arguments.end(), {"--cached", "--", entry.path});
    }
    else if (!entry.originalPath.empty()) {
        arguments.insert(arguments.end(),
                         {"-M", "HEAD", "--", entry.originalPath, entry.path});
    }
    else {
        arguments.insert(arguments.end(), {"HEAD", "--", entry.path});
    }
    return Command{std::move(arguments), repositoryRoot};
}

bool isGitDiffSuccess(const Command &command, const CommandResult &result) {
    return result.exitCode == 0 ||
           (result.exitCode == 1 && hasNoIndex(command));
}

FString formatGitDiff(std::string_view diff) {
    auto lines = std::vector<FString>{};
    while (!diff.empty()) {
        const auto end = diff.find('\n');
        const auto line = diff.substr(0, end);
        diff.remove_prefix(end == std::string_view::npos ? diff.size()
                                                         : end + 1);

        auto format = static_cast<FormatType>(Palette::standard);
        if (line.starts_with("diff ") || line.starts_with("index ") ||
            line.starts_with("--- ") || line.starts_with("+++ ") ||
            line.starts_with("new file") || line.starts_with("deleted file") ||
            line.starts_with("similarity") || line.starts_with("rename ") ||
            line.starts_with("old mode") || line.starts_with("new mode")) {
            format = Palette::comment;
        }
        else if (line.starts_with("commit ")) {
            format = Palette::statement; // From git show.
        }
        else if (line.starts_with("Author") || line.starts_with("Commit") ||
                 line.starts_with("Date:") || line.starts_with("Merge:")) {
            format = Palette::comment;
        }
        else if (line.starts_with("@@")) {
            format = Palette::statement;
        }
        else if (line.starts_with("+")) {
            format = Palette::string;
        }
        else if (line.starts_with("-")) {
            format = Palette::error;
        }
        lines.emplace_back(std::string{line}, format);
    }
    return FString::join(lines);
}

std::filesystem::path canonicalPath(const std::filesystem::path &path) {
    auto error = std::error_code{};
    auto ret = std::filesystem::weakly_canonical(path, error);
    if (error) {
        return std::filesystem::absolute(path, error).lexically_normal();
    }
    return ret;
}

size_t gitDiffFileLine(std::string_view diff, size_t line) {
    auto fileLine = size_t{0};
    auto inHunk = false;
    for (size_t i = 0; i <= line && !diff.empty(); ++i) {
        const auto end = diff.find('\n');
        const auto text = diff.substr(0, end);
        diff.remove_prefix(end == std::string_view::npos ? diff.size()
                                                         : end + 1);
        if (text.starts_with("@@")) {
            // "@@ -a,b +c,d @@": the new version starts at line c.
            const auto plus = text.find('+');
            if (plus != std::string_view::npos) {
                auto start = size_t{0};
                for (auto j = plus + 1;
                     j < text.size() && std::isdigit(text[j]);
                     ++j) {
                    start = start * 10 + static_cast<size_t>(text[j] - '0');
                }
                fileLine = start > 0 ? start - 1 : 0;
                inHunk = true;
            }
            continue;
        }
        if (i == line || !inHunk) {
            continue;
        }
        if (!text.starts_with("-") && !text.starts_with("\\")) {
            ++fileLine; // A context or added line.
        }
    }
    return fileLine;
}

GitDiff gitDiffOf(ICommandRunner &runner, const std::filesystem::path &file) {
    auto ret = GitDiff{};
    const auto path = canonicalPath(file);

    const auto topLevel = runner.run(
        {{"git", "rev-parse", "--show-toplevel"}, path.parent_path()});
    if (topLevel.exitCode) {
        ret.error = "Not in a git repository";
        return ret;
    }
    ret.repository = std::filesystem::path{trimNewline(topLevel.output)};
    ret.relative = path.lexically_relative(ret.repository).generic_string();

    // The whole status, so a rename is reported with both of its paths.
    const auto status = runner.run(
        {{"git", "status", "--porcelain=v1", "-z", "--untracked-files=all"},
         ret.repository});
    if (status.exitCode) {
        ret.error = "git status failed: " + status.errors;
        return ret;
    }
    const auto entries = parseGitStatus(status.output);
    const auto entry =
        std::find_if(entries.begin(), entries.end(), [&ret](const auto &e) {
            return e.path == ret.relative;
        });
    if (entry == entries.end()) {
        return ret; // No changes.
    }

    const auto hasHead =
        runner
            .run({{"git", "rev-parse", "--verify", "--quiet", "HEAD"},
                  ret.repository})
            .exitCode == 0;
    const auto command = gitDiffCommand(*entry, ret.repository, hasHead);
    const auto result = runner.run(command);
    if (!isGitDiffSuccess(command, result)) {
        ret.error = "git diff failed: " + result.errors;
        return ret;
    }
    ret.changed = true;
    ret.diff = result.output;
    return ret;
}

void showGitDiff(std::shared_ptr<IEnvironment> env,
                 const std::filesystem::path &file) {
    const auto path = canonicalPath(file);
    auto &context = env->context();
    // Git on the job thread: a large repository must not stop the editor.
    context.jobQueue().addTask([weak = std::weak_ptr{env}, path, &context] {
        auto core = weak.lock();
        if (!core) {
            return;
        }
        auto diff = gitDiffOf(core->core().commandRunner(), path);
        context.guiQueue().addTask([weak, path, diff = std::move(diff)] {
            auto env = weak.lock();
            if (!env) {
                return;
            }
            if (!diff.error.empty()) {
                if (diff.repository.empty()) {
                    env->statusMessage(FString{diff.error});
                }
                else {
                    logError(diff.error);
                    env->statusMessage({"git failed, see the console"});
                }
                return;
            }
            if (!diff.changed) {
                env->statusMessage(FString{"No changes in " + diff.relative});
                return;
            }
            const auto title = "git diff " + diff.relative;
            showReadOnly(env, title, formatGitDiff(diff.diff), [&] {
                return std::make_unique<GitDiffFile>(
                    title, path, diff.repository);
            });
            env->mainWindow().updateTitle();
        });
    });
}

namespace {

/// Replaces the text of the read-only buffer `buffer` with `text`, keeping
/// the cursors of the editors showing it on their lines.
void replaceShownText(std::shared_ptr<IEnvironment> env,
                      Buffer &buffer,
                      FString text) {
    auto &window = env->mainWindow();
    auto positions = std::vector<std::pair<Editor *, Position>>{};
    for (auto &editor : window.editors()) {
        if (&editor->buffer() == &buffer) {
            positions.push_back({editor.get(), editor->cursor().pos()});
        }
    }
    buffer.clear();
    buffer.history().clear();
    insert(buffer.end(), std::move(text));
    buffer.isColorsOld(false);
    buffer.isChanged(false);
    const auto lines = buffer.lines().size();
    for (auto &[editor, position] : positions) {
        const auto y = std::min<size_t>(position.y(), lines ? lines - 1 : 0);
        const auto width = buffer.lines().at(y).size();
        editor->cursor({buffer, std::min<size_t>(position.x(), width), y});
    }
    window.triggerRedraw();
}

void refreshGitDiff(std::shared_ptr<IEnvironment> env,
                    std::shared_ptr<Buffer> buffer) {
    auto *file = dynamic_cast<GitDiffFile *>(buffer->file());
    if (!file) {
        return;
    }
    if (file->refreshing) {
        file->again = true; // Once more after this one, with what is new.
        return;
    }
    file->refreshing = true;
    auto &context = env->context();
    context.jobQueue().addTask([env = std::weak_ptr{env},
                                weak = std::weak_ptr{buffer},
                                path = file->file(),
                                &context] {
        auto core = env.lock();
        if (!core) {
            return;
        }
        auto diff = gitDiffOf(core->core().commandRunner(), path);
        context.guiQueue().addTask([env, weak, diff = std::move(diff)] {
            auto locked = env.lock();
            auto buffer = weak.lock();
            if (!locked || !buffer) {
                return;
            }
            auto *file = dynamic_cast<GitDiffFile *>(buffer->file());
            if (!file) {
                return;
            }
            file->refreshing = false;
            if (diff.error.empty()) {
                replaceShownText(locked,
                                 *buffer,
                                 diff.changed ? formatGitDiff(diff.diff)
                                              : FString{"No changes in " +
                                                        diff.relative + "\n"});
            }
            if (std::exchange(file->again, false)) {
                refreshGitDiff(locked, buffer);
            }
        });
    });
}

} // namespace

void refreshGitDiffs(std::shared_ptr<IEnvironment> env,
                     const std::filesystem::path &changed) {
    auto path = std::optional<std::filesystem::path>{};
    for (auto &buffer : env->core().files().buffers()) {
        auto *file = dynamic_cast<GitDiffFile *>(buffer->file());
        if (!file) {
            continue;
        }
        if (!path) {
            // As the diff view's path: the watched directory may be reached
            // through a symlink.
            path = canonicalPath(changed);
        }
        const auto git = file->repository() / ".git";
        const auto concerns = *path == file->file() || *path == git / "index" ||
                              *path == git / "HEAD";
        if (concerns) {
            refreshGitDiff(env, buffer);
        }
    }
}

void showReadOnly(std::shared_ptr<IEnvironment> env,
                  const std::string &title,
                  FString text,
                  const std::function<std::unique_ptr<IFile>()> &makeFile) {
    // The same view again shows the new text in the buffer already open.
    auto buffer = env->core().files().findReadOnly(title);
    if (buffer) {
        buffer->clear();
        buffer->history().clear();
    }
    else {
        buffer = env->core().files().create();
        buffer->assignFile(makeFile ? makeFile()
                                    : std::make_unique<UnsavableFile>(title));
    }
    insert(buffer->end(), text);
    // Keep the colors; the view is for reading, not saving.
    buffer->isColorsOld(false);
    buffer->isChanged(false);
    if (&env->editor().buffer() != buffer.get()) {
        env->editor().buffer(buffer);
    }
    env->editor().cursor({*buffer, 0, 0});
    // For back and forward (see MainWindow::open).
    env->mainWindow().jumpList().updatePosition(
        env->editor().shared_from_this());
}

void showDiff(std::shared_ptr<IEnvironment> env,
              const std::string &title,
              std::string_view diff) {
    showReadOnly(env, title, formatGitDiff(diff));
}

void showDiffWithDisk(std::shared_ptr<IEnvironment> env) {
    auto &buffer = env->editor().buffer();
    auto *file = buffer.file();
    if (!file) {
        env->statusMessage({"The current buffer has no file"});
        return;
    }
    const auto name = file->path().filename().string();
    const auto disk = file->readDisk();
    if (!disk) {
        env->statusMessage(FString{"Cannot read " + name + " from disk"});
        return;
    }
    const auto diff = unifiedDiff(*disk, fileBytes(buffer));
    if (diff.empty()) {
        env->statusMessage(FString{name + " is the same as on disk"});
        return;
    }
    showDiff(env,
             "disk diff " + name,
             "--- disk/" + name + "\n+++ buffer/" + name + "\n" + diff);
}
