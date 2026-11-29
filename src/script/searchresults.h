#pragma once

#include "files/unsavablefile.h"
#include "script/ienvironment.h"
#include "text/fstring.h"
#include "text/trackedposition.h"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class Buffer;

/// One place in a list of results (find in project, references).
struct SearchResult {
    std::filesystem::path path;
    size_t line = 0;  ///< From 0
    size_t begin = 0; ///< The match, in characters
    size_t end = 0;
    std::string text; ///< The line, as it was searched

    bool operator==(const SearchResult &) const = default;
};

/// The text of a results view: `header`, then the results grouped by file
/// (paths from `root`) with the matches highlighted. `lineOf[i]` is the
/// line that shows result i.
FString formatResults(const std::string &header,
                      const std::vector<SearchResult> &results,
                      const std::filesystem::path &root,
                      std::vector<size_t> &lineOf);

/// The file of a results view: knows which result each of its lines is.
class ResultsFile : public UnsavableFile {
public:
    ResultsFile(std::string title,
                std::vector<SearchResult> results,
                std::vector<size_t> lineOf);

    const std::vector<SearchResult> &results() const {
        return _results;
    }
    /// New results (more came, see updateResults).
    void reset(std::vector<SearchResult> results, std::vector<size_t> lineOf);

    /// The result shown on line `line` of the view, if it shows one.
    std::optional<size_t> resultAt(size_t line) const;
    /// The line of the view that shows result `index`.
    size_t lineOf(size_t index) const {
        return _lineOf.at(index);
    }

    /// The result last opened from the view (for next/previous result).
    std::optional<size_t> current;

    /// Where result `index` is now: it follows edits of its file once the
    /// file is open (see track).
    Position position(size_t index) const;
    /// Starts following the results in the files open in `env`.
    void track(IEnvironment &env);

private:
    std::vector<SearchResult> _results;
    std::vector<size_t> _lineOf;             ///< By result
    std::vector<TrackedPosition> _positions; ///< By result, once open
};

/// Shows `results` in a read-only view named `title` (one view per title,
/// replaced by a new search). See formatResults.
void showResults(std::shared_ptr<IEnvironment> env,
                 const std::string &title,
                 const std::string &header,
                 std::vector<SearchResult> results,
                 const std::filesystem::path &root);

/// As showResults, but a view already open with `title` gets the new
/// results in place, its cursor kept (for results that come in while a
/// search runs).
void updateResults(std::shared_ptr<IEnvironment> env,
                   const std::string &title,
                   const std::string &header,
                   std::vector<SearchResult> results,
                   const std::filesystem::path &root);

/// The word (letters, digits, _) at the cursor of `editor`, or empty.
std::string wordUnderCursor(class Editor &editor);

/// Line `line` of `path`: from its open buffer (also unsaved), else from
/// the file; empty if there is none.
std::string lineText(IEnvironment &env,
                     const std::filesystem::path &path,
                     size_t line);

/// The results file of `buffer`'s view, or null.
ResultsFile *resultsFile(Buffer &buffer);
