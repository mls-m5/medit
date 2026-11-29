#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/// How a query matches (see docs/search-design.md).
struct SearchOptions {
    bool matchCase = false; ///< Else "abc" also finds "ABC" (and "å" "Å")
    bool wholeWord = false; ///< Only where the match is not inside a word
    bool regex = false;     ///< A regular expression (PCRE2 if built with it)

    bool operator==(const SearchOptions &) const = default;
};

/// One match, in characters (as Position.x counts), on one line.
struct SearchMatch {
    size_t line = 0;
    size_t begin = 0;
    size_t end = 0;

    bool operator==(const SearchMatch &) const = default;
};

/// A query prepared for searching many lines (a regex is compiled once).
class Searcher {
public:
    Searcher(std::string_view query, SearchOptions options);
    ~Searcher();
    Searcher(const Searcher &) = delete;
    Searcher &operator=(const Searcher &) = delete;
    Searcher(Searcher &&) noexcept;
    Searcher &operator=(Searcher &&) noexcept;

    /// Why the query cannot be used (an invalid regex), or empty.
    const std::string &error() const {
        return _error;
    }
    /// A query that can find something: not empty, and valid.
    bool valid() const;

    /// Adds the matches in `line` (UTF-8, without its newline), numbered
    /// `lineIndex`, to `out`, until `out` has `limit` matches.
    void findInLine(std::string_view line,
                    size_t lineIndex,
                    std::vector<SearchMatch> &out,
                    size_t limit) const;

    /// What `match` in `line` is replaced with: `replacement` as it is, or
    /// for a regex with $0 (the match) and $1-$9 (its groups) filled in;
    /// "$$" is a "$".
    std::string replacement(std::string_view line,
                            const SearchMatch &match,
                            std::string_view replacement) const;

    /// The matches in `text` (lines separated by '\n'), at most `limit`.
    std::vector<SearchMatch> findAll(std::string_view text,
                                     size_t limit = 100000) const;

private:
    struct Regex;

    std::u32string _query; ///< Folded unless matchCase
    SearchOptions _options;
    std::string _error;
    std::unique_ptr<Regex> _regex;
};

/// The matches of `query` in `text`, at most `limit`. An invalid regex gives
/// no matches and `error` says why.
std::vector<SearchMatch> findAll(std::string_view text,
                                 std::string_view query,
                                 const SearchOptions &options,
                                 size_t limit,
                                 std::string &error);
