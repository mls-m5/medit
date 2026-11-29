#pragma once

#include "script/ienvironment.h"
#include "script/searchresults.h"
#include "text/search.h"
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/// What to find in the project's files (see docs/search-design.md).
struct ProjectSearch {
    std::string query;
    SearchOptions options;
    /// Globs separated by commas, `!` before one excludes; empty for every
    /// file. A glob without `/` matches the file name in any directory;
    /// `*` does not cross `/`, `**` does.
    std::string files;
};

/// Whether `pattern` (`*`, `**`, `?`) matches all of `text`.
bool globMatch(std::string_view pattern, std::string_view text);

/// Whether `relative` (a path from the project root) is one of `filter`'s.
bool matchesFileFilter(const std::string &filter,
                       const std::filesystem::path &relative);

/// A file to search: its text if it is open (also unsaved), else it is read
/// from disk.
struct SearchFile {
    std::filesystem::path path;
    std::optional<std::string> text;
};

/// The results of `searcher` in `files`, at most `limit`; `truncated` says
/// if there were more. Binary files (a NUL in the first 8 KB) and files
/// over 4 MB are skipped. Stops early when `stop()` says so. Any thread.
/// `progress` gets the results so far and the number of files searched,
/// now and then (about five times a second).
std::vector<SearchResult> searchFiles(
    const std::vector<SearchFile> &files,
    const Searcher &searcher,
    size_t limit,
    bool &truncated,
    const std::function<bool()> &stop = {},
    const std::function<void(const std::vector<SearchResult> &, size_t)>
        &progress = {});

/// Searches the project's files on the job thread and shows the results
/// (see showResults); a new search stops the one before.
void findInProject(std::shared_ptr<IEnvironment> env, ProjectSearch search);
