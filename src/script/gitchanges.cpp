#include "script/gitchanges.h"
#include "core/coreenvironment.h"
#include "core/files.h"
#include "core/ijobqueue.h"
#include "script/gitdiff.h"
#include "syntax/palette.h"
#include "text/annotations.h"
#include "text/buffer.h"
#include "views/mainwindow.h"
#include <set>

namespace {

constexpr auto addedSource = "git-added";
constexpr auto modifiedSource = "git-modified";
constexpr auto removedSource = "git-removed";

void registerChangeKinds() {
    static const auto done = [] {
        auto kind = AnnotationKind{};
        kind.priority = 5; // Below notes: an error on the line goes first.
        kind.sign = "+";
        kind.asciiSign = "+";
        kind.signFormat = Palette::signAdded;
        registerAnnotationKind(addedSource, kind);
        kind.sign = "~";
        kind.asciiSign = "~";
        kind.signFormat = Palette::signModified;
        registerAnnotationKind(modifiedSource, kind);
        kind.sign = "-";
        kind.asciiSign = "-";
        kind.signFormat = Palette::signRemoved;
        registerAnnotationKind(removedSource, kind);
        return true;
    }();
    (void)done;
}

/// The number after `prefix` ('+' or '-') in a hunk header, and its count
/// (1 when it is left out): "@@ -3,2 +3 @@".
std::pair<size_t, size_t> hunkRange(std::string_view header, char prefix) {
    const auto at = header.find(prefix, 2);
    if (at == std::string_view::npos) {
        return {0, 0};
    }
    auto start = size_t{0};
    auto i = at + 1;
    for (; i < header.size() && std::isdigit(header[i]); ++i) {
        start = start * 10 + static_cast<size_t>(header[i] - '0');
    }
    auto count = size_t{1};
    if (i < header.size() && header[i] == ',') {
        count = 0;
        for (++i; i < header.size() && std::isdigit(header[i]); ++i) {
            count = count * 10 + static_cast<size_t>(header[i] - '0');
        }
    }
    return {start, count};
}

/// The paths being made now, so that a burst of changes runs git once more,
/// not once for each.
std::set<std::filesystem::path> &running() {
    static auto paths = std::set<std::filesystem::path>{};
    return paths;
}
std::set<std::filesystem::path> &again() {
    static auto paths = std::set<std::filesystem::path>{};
    return paths;
}

} // namespace

std::vector<LineChange> parseLineChanges(std::string_view diff) {
    auto ret = std::vector<LineChange>{};
    while (!diff.empty()) {
        const auto end = diff.find('\n');
        const auto line = diff.substr(0, end);
        diff.remove_prefix(end == std::string_view::npos ? diff.size()
                                                         : end + 1);
        if (!line.starts_with("@@")) {
            continue;
        }
        const auto [oldStart, oldCount] = hunkRange(line, '-');
        const auto [newStart, newCount] = hunkRange(line, '+');
        (void)oldStart;
        if (newCount == 0) {
            // Removed after line newStart: shown on the line that follows.
            ret.push_back({LineChange::Removed, newStart});
            continue;
        }
        const auto kind =
            oldCount == 0 ? LineChange::Added : LineChange::Modified;
        for (size_t i = 0; i < newCount; ++i) {
            ret.push_back({kind, newStart - 1 + i});
        }
    }
    return ret;
}

std::vector<LineChange> gitLineChanges(ICommandRunner &runner,
                                       const std::filesystem::path &file) {
    const auto path = canonicalPath(file);
    const auto result = runner.run({{"git",
                                     "diff",
                                     "-U0",
                                     "--no-color",
                                     "--no-ext-diff",
                                     "HEAD",
                                     "--",
                                     path.filename().string()},
                                    path.parent_path()});
    if (result.exitCode != 0) {
        return {}; // No repository, no HEAD, or not a file Git knows.
    }
    return parseLineChanges(result.output);
}

void refreshLineChanges(std::shared_ptr<IEnvironment> env,
                        const std::filesystem::path &path) {
    if (running().contains(path)) {
        again().insert(path);
        return;
    }
    running().insert(path);
    auto &context = env->context();
    context.jobQueue().addTask([weak = std::weak_ptr{env}, path, &context] {
        auto core = weak.lock();
        if (!core) {
            return;
        }
        auto changes = gitLineChanges(core->core().commandRunner(), path);
        context.guiQueue().addTask([weak, path, changes] {
            running().erase(path);
            auto env = weak.lock();
            if (!env) {
                return;
            }
            if (auto buffer = env->core().files().find(path)) {
                registerChangeKinds();
                auto added = std::vector<Diagnostics::Diagnostic>{};
                auto modified = std::vector<Diagnostics::Diagnostic>{};
                auto removed = std::vector<Diagnostics::Diagnostic>{};
                const auto last =
                    buffer->lines().empty() ? 0 : buffer->lines().size() - 1;
                for (auto &change : changes) {
                    const auto line = std::min(change.line, last);
                    auto &list = change.kind == LineChange::Added ? added
                                 : change.kind == LineChange::Modified
                                     ? modified
                                     : removed;
                    const auto *source =
                        change.kind == LineChange::Added      ? addedSource
                        : change.kind == LineChange::Modified ? modifiedSource
                                                              : removedSource;
                    list.push_back({
                        .type = DiagnosticType::Note,
                        .source = source,
                        .message = {},
                        .range = {{0, line}, {0, line}},
                    });
                }
                auto &diagnostics = buffer->diagnostics();
                diagnostics.publish(addedSource, std::move(added));
                diagnostics.publish(modifiedSource, std::move(modified));
                diagnostics.publish(removedSource, std::move(removed));
                env->mainWindow().triggerRedraw(); // Not an edit: draw
            }
            if (again().erase(path)) {
                refreshLineChanges(env, path);
            }
        });
    });
}

void refreshLineChangesFor(std::shared_ptr<IEnvironment> env,
                           const std::filesystem::path &changed) {
    const auto name = changed.filename();
    const auto isGit = changed.parent_path().filename() == ".git" &&
                       (name == "index" || name == "HEAD");
    for (auto &buffer : env->core().files().buffers()) {
        auto *file = buffer->file();
        if (!file || file->isReadOnly() || buffer->path().empty()) {
            continue;
        }
        if (buffer->path() == changed || isGit) {
            refreshLineChanges(env, buffer->path());
        }
    }
}
