#include "script/findinproject.h"
#include "core/coreenvironment.h"
#include "core/ijobqueue.h"
#include "files/project.h"
#include "text/buffer.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>

namespace {

constexpr size_t maxFileSize = 4 * 1024 * 1024;
constexpr size_t maxResults = 10000;

/// Increases with each search: an older one stops and is not shown.
std::atomic<size_t> searchGeneration = 0;

/// The first results of search `generation` shown, on the GUI thread: they
/// bring the view up, later ones leave the editor where it is.
bool isFirstUpdate(size_t generation) {
    static auto shown = size_t{0};
    if (shown == generation) {
        return false;
    }
    shown = generation;
    return true;
}

/// The query of the view's results, for replacing with regex groups.
void rememberSearch(IEnvironment &env, const ProjectSearch &search) {
    if (auto buffer =
            env.core().files().findReadOnly("Find: " + search.query)) {
        if (auto *file = resultsFile(*buffer)) {
            file->search = std::pair{search.query, search.options};
        }
    }
}

std::vector<std::string> splitFilter(const std::string &filter) {
    auto ret = std::vector<std::string>{};
    auto current = std::string{};
    for (char c : filter + ",") {
        if (c == ',') {
            auto begin = current.find_first_not_of(' ');
            auto end = current.find_last_not_of(' ');
            if (begin != std::string::npos) {
                ret.push_back(current.substr(begin, end - begin + 1));
            }
            current.clear();
        }
        else {
            current += c;
        }
    }
    return ret;
}

std::optional<std::string> readText(const std::filesystem::path &path) {
    auto error = std::error_code{};
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > maxFileSize) {
        return std::nullopt;
    }
    auto file = std::ifstream{path, std::ios::binary};
    if (!file) {
        return std::nullopt;
    }
    auto ss = std::ostringstream{};
    ss << file.rdbuf();
    auto text = ss.str();
    // Binary: a NUL near the start.
    if (text.substr(0, 8192).find('\0') != std::string::npos) {
        return std::nullopt;
    }
    return text;
}

} // namespace

bool globMatch(std::string_view pattern, std::string_view text) {
    if (pattern.empty()) {
        return text.empty();
    }
    if (pattern.starts_with("**")) {
        auto rest = pattern.substr(2);
        if (rest.starts_with("/")) {
            // "**/x": x here, or in any directory below.
            if (globMatch(rest.substr(1), text)) {
                return true;
            }
        }
        for (size_t i = 0; i <= text.size(); ++i) {
            if (globMatch(rest, text.substr(i))) {
                return true;
            }
        }
        return false;
    }
    if (pattern.front() == '*') {
        for (size_t i = 0; i <= text.size(); ++i) {
            if (globMatch(pattern.substr(1), text.substr(i))) {
                return true;
            }
            if (i < text.size() && text[i] == '/') {
                break; // * does not cross directories.
            }
        }
        return false;
    }
    if (text.empty()) {
        return false;
    }
    if (pattern.front() == '?' ? text.front() != '/'
                               : pattern.front() == text.front()) {
        return globMatch(pattern.substr(1), text.substr(1));
    }
    return false;
}

bool matchesFileFilter(const std::string &filter,
                       const std::filesystem::path &relative) {
    const auto path = relative.generic_string();
    const auto name = relative.filename().string();
    auto matches = [&](const std::string &glob) {
        return glob.find('/') == std::string::npos ? globMatch(glob, name)
                                                   : globMatch(glob, path);
    };
    auto included = true;
    auto hasIncludes = false;
    auto anyInclude = false;
    for (auto &glob : splitFilter(filter)) {
        if (glob.front() == '!') {
            if (matches(glob.substr(1))) {
                return false;
            }
            continue;
        }
        hasIncludes = true;
        anyInclude = anyInclude || matches(glob);
    }
    if (hasIncludes) {
        included = anyInclude;
    }
    return included;
}

std::vector<SearchResult> searchFiles(
    const std::vector<SearchFile> &files,
    const Searcher &searcher,
    size_t limit,
    bool &truncated,
    const std::function<bool()> &stop,
    const std::function<void(const std::vector<SearchResult> &, size_t)>
        &progress) {
    auto ret = std::vector<SearchResult>{};
    truncated = false;
    auto matches = std::vector<SearchMatch>{};
    auto lastProgress = std::chrono::steady_clock::now();
    auto done = size_t{0};
    for (auto &file : files) {
        if (stop && stop()) {
            return {};
        }
        if (progress) {
            using namespace std::chrono_literals;
            const auto now = std::chrono::steady_clock::now();
            if (now - lastProgress > 200ms) {
                lastProgress = now;
                progress(ret, done);
            }
        }
        ++done;
        auto text = file.text ? file.text : readText(file.path);
        if (!text) {
            continue;
        }
        auto view = std::string_view{*text};
        auto lineIndex = size_t{0};
        while (true) {
            const auto end = view.find('\n');
            const auto line = view.substr(0, end);
            matches.clear();
            searcher.findInLine(
                line, lineIndex, matches, limit - ret.size() + 1);
            for (size_t i = 0; i < matches.size(); ++i) {
                if (ret.size() >= limit) {
                    truncated = true;
                    return ret;
                }
                ret.push_back({file.path,
                               matches[i].line,
                               matches[i].begin,
                               matches[i].end,
                               std::string{line}});
            }
            if (end == std::string_view::npos) {
                break;
            }
            view.remove_prefix(end + 1);
            ++lineIndex;
        }
    }
    return ret;
}

void findInProject(std::shared_ptr<IEnvironment> env, ProjectSearch search) {
    auto searcher = std::make_shared<Searcher>(search.query, search.options);
    if (!searcher->error().empty()) {
        env->statusMessage(FString{"find: " + searcher->error()});
        return;
    }
    if (!searcher->valid()) {
        return;
    }
    // On this thread: the file list and the open buffers' text.
    auto &project = env->project();
    const auto root = project.settings().root;
    auto files = std::vector<SearchFile>{};
    for (auto &path : project.allFiles()) {
        auto relative = path.lexically_relative(root);
        if (!search.files.empty() &&
            !matchesFileFilter(search.files, relative)) {
            continue;
        }
        auto file = SearchFile{path, std::nullopt};
        if (auto buffer = env->core().files().find(path)) {
            file.text = buffer->text();
        }
        files.push_back(std::move(file));
    }
    const auto generation = ++searchGeneration;
    env->statusMessage(FString{"finding " + search.query + " in " +
                               std::to_string(files.size()) + " files..."});
    auto weak = std::weak_ptr{env};
    env->context().jobQueue().addTask(
        [weak, files = std::move(files), searcher, generation, search, root] {
            auto truncated = false;
            // What is found so far, now and then.
            auto progress = [&](const std::vector<SearchResult> &sofar,
                                size_t done) {
                auto env = weak.lock();
                if (!env) {
                    return;
                }
                env->context().guiQueue().addTask(
                    [weak,
                     sofar,
                     done,
                     generation,
                     search,
                     root,
                     count = files.size()]() mutable {
                        auto env = weak.lock();
                        if (!env || searchGeneration != generation) {
                            return;
                        }
                        // Before sofar is moved: the order of the arguments is
                        // not given.
                        auto status = "Finding \"" + search.query +
                                      "\": " + std::to_string(done) + " of " +
                                      std::to_string(count) + " files, " +
                                      std::to_string(sofar.size()) +
                                      " matches so far...";
                        updateResults(env,
                                      "Find: " + search.query,
                                      status,
                                      sofar,
                                      root,
                                      isFirstUpdate(generation));
                        rememberSearch(*env, search);
                    });
            };
            auto results = searchFiles(
                files,
                *searcher,
                maxResults,
                truncated,
                [&] { return searchGeneration != generation; },
                progress);
            if (searchGeneration != generation) {
                return; // A newer search.
            }
            auto env = weak.lock();
            if (!env) {
                return;
            }
            env->context().guiQueue().addTask([weak,
                                               results = std::move(results),
                                               truncated,
                                               generation,
                                               search,
                                               count = files.size(),
                                               root]() mutable {
                auto env = weak.lock();
                if (!env || searchGeneration != generation) {
                    return;
                }
                auto inFiles = std::vector<std::filesystem::path>{};
                for (auto &r : results) {
                    if (inFiles.empty() || inFiles.back() != r.path) {
                        inFiles.push_back(r.path);
                    }
                }
                auto header = "Find \"" + search.query + "\" in " +
                              std::to_string(count) +
                              " files: " + std::to_string(results.size()) +
                              (truncated ? "+" : "") + " matches in " +
                              std::to_string(inFiles.size()) + " files";
                auto options = std::string{};
                if (search.options.matchCase) {
                    options += "match case, ";
                }
                if (search.options.wholeWord) {
                    options += "whole word, ";
                }
                if (search.options.regex) {
                    options += "regex, ";
                }
                if (!search.files.empty()) {
                    options += "files " + search.files + ", ";
                }
                if (!options.empty()) {
                    header +=
                        " (" + options.substr(0, options.size() - 2) + ")";
                }
                if (truncated) {
                    header += "; stopped at " + std::to_string(maxResults);
                }
                const auto shown = results.size();
                updateResults(env,
                              "Find: " + search.query,
                              header,
                              std::move(results),
                              root,
                              isFirstUpdate(generation));
                rememberSearch(*env, search);
                env->statusMessage(
                    FString{shown ? std::to_string(shown) + " matches"
                                  : "no matches for " + search.query});
            });
        });
}
