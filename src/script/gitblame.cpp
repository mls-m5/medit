#include "script/gitblame.h"
#include "core/coreenvironment.h"
#include "core/ijobqueue.h"
#include "script/gitdiff.h"
#include "text/buffer.h"
#include "views/mainwindow.h"
#include <chrono>
#include <cstdio>
#include <map>
#include <sstream>

namespace {

bool isHash(std::string_view word) {
    if (word.size() != 40) {
        return false;
    }
    for (auto c : word) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

/// "+0130" as minutes.
int parseTimeZone(std::string_view text) {
    if (text.size() != 5 || (text[0] != '+' && text[0] != '-')) {
        return 0;
    }
    const auto hours = (text[1] - '0') * 10 + (text[2] - '0');
    const auto minutes = (text[3] - '0') * 10 + (text[4] - '0');
    const auto total = hours * 60 + minutes;
    return text[0] == '-' ? -total : total;
}

/// What is known of the blame of one file; on the GUI thread.
struct BlameEntry {
    std::vector<BlameLine> lines;
    long revision = -1; ///< The buffer's revision when it was asked for
    bool isRunning = false;
    bool isKnown = false;
};

std::map<std::filesystem::path, BlameEntry> &blames() {
    static auto map = std::map<std::filesystem::path, BlameEntry>{};
    return map;
}

void requestBlame(std::shared_ptr<IEnvironment> env,
                  const std::filesystem::path &path,
                  long revision) {
    auto &entry = blames()[path];
    entry.isRunning = true;
    auto &context = env->context();
    context.jobQueue().addTask(
        [weak = std::weak_ptr{env}, path, revision, &context] {
            auto core = weak.lock();
            if (!core) {
                return;
            }
            auto lines = gitBlame(core->core().commandRunner(), path);
            context.guiQueue().addTask(
                [weak, path, revision, lines = std::move(lines)]() mutable {
                    auto env = weak.lock();
                    if (!env) {
                        return;
                    }
                    auto &entry = blames()[path];
                    entry.isRunning = false;
                    entry.isKnown = true;
                    entry.revision = revision;
                    entry.lines = std::move(lines);
                    env->mainWindow().triggerRedraw();
                });
        });
}

} // namespace

bool BlameLine::isCommitted() const {
    return hash.find_first_not_of('0') != std::string::npos;
}

std::vector<BlameLine> parseBlame(std::string_view porcelain) {
    auto ret = std::vector<BlameLine>{};
    auto commits = std::map<std::string, BlameLine, std::less<>>{};
    auto *current = static_cast<BlameLine *>(nullptr);
    auto in = std::istringstream{std::string{porcelain}};
    for (std::string line; std::getline(in, line);) {
        if (line.empty()) {
            continue;
        }
        if (line.front() == '\t') {
            // The line's text ends its entry.
            if (current) {
                ret.push_back(*current);
            }
            current = nullptr;
            continue;
        }
        const auto space = line.find(' ');
        const auto word = std::string_view{line}.substr(0, space);
        const auto rest = space == std::string::npos
                              ? std::string_view{}
                              : std::string_view{line}.substr(space + 1);
        if (!current && isHash(word)) {
            auto &commit = commits[std::string{word}];
            commit.hash = word;
            current = &commit;
            continue;
        }
        if (!current) {
            continue;
        }
        if (word == "author") {
            current->author = rest;
        }
        else if (word == "author-time") {
            current->time = std::atoll(std::string{rest}.c_str());
        }
        else if (word == "author-tz") {
            current->timeZone = parseTimeZone(rest);
        }
        else if (word == "summary") {
            current->summary = rest;
        }
    }
    return ret;
}

std::vector<BlameLine> gitBlame(ICommandRunner &runner,
                                const std::filesystem::path &file) {
    const auto path = canonicalPath(file);
    const auto result = runner.run(
        {{"git", "blame", "--porcelain", "--", path.filename().string()},
         path.parent_path()});
    if (result.exitCode != 0) {
        return {}; // No repository, or not a file Git knows.
    }
    return parseBlame(result.output);
}

std::string formatBlame(const BlameLine &line) {
    if (!line.isCommitted()) {
        return "not committed yet";
    }
    using namespace std::chrono;
    const auto local = sys_seconds{seconds{line.time}} + minutes{line.timeZone};
    const auto date = year_month_day{floor<days>(local)};
    char text[16] = {};
    std::snprintf(text,
                  sizeof(text),
                  "%04d-%02u-%02u",
                  static_cast<int>(date.year()),
                  static_cast<unsigned>(date.month()),
                  static_cast<unsigned>(date.day()));
    return line.author + ", " + text + ": " + line.summary;
}

std::optional<BlameLine> blameForLine(std::shared_ptr<IEnvironment> env,
                                      Buffer &buffer,
                                      size_t line) {
    if (buffer.isChanged() || !buffer.file() || buffer.path().empty()) {
        return std::nullopt;
    }
    const auto revision = buffer.history().revision();
    auto &entry = blames()[buffer.path()];
    if (!entry.isRunning && (!entry.isKnown || entry.revision != revision)) {
        requestBlame(env, buffer.path(), revision);
    }
    if (!entry.isKnown || entry.revision != revision ||
        line >= entry.lines.size()) {
        return std::nullopt;
    }
    return entry.lines.at(line);
}

void forgetBlameFor(const std::filesystem::path &changed) {
    const auto text = changed.generic_string();
    const auto isGit =
        text.find("/.git/") != std::string::npos || text.ends_with("/.git");
    for (auto &[path, entry] : blames()) {
        if (isGit || path == changed) {
            entry.isKnown = false;
        }
    }
}

std::optional<std::string> fitStatusText(const std::string &text,
                                         size_t room,
                                         size_t least) {
    if (room < least || room == 0) {
        return std::nullopt;
    }
    // By characters (as the status line is drawn), not bytes.
    auto isStart = [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    };
    auto count = size_t{0};
    for (auto c : text) {
        count += isStart(c);
    }
    if (count <= room) {
        return text;
    }
    // Room for room - 1 characters and the …
    auto kept = size_t{0};
    auto end = size_t{0};
    for (; end < text.size(); ++end) {
        if (isStart(text[end]) && kept++ == room - 1) {
            break;
        }
    }
    return text.substr(0, end) + "…";
}
