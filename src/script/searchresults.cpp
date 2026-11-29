#include "script/searchresults.h"
#include "script/gitdiff.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include <algorithm>

FString formatResults(const std::string &header,
                      const std::vector<SearchResult> &results,
                      const std::filesystem::path &root,
                      std::vector<size_t> &lineOf) {
    auto ret = FString{header, Palette::comment};
    auto line = size_t{0};
    lineOf.assign(results.size(), 0);
    auto lastPath = std::filesystem::path{};
    for (size_t i = 0; i < results.size(); ++i) {
        auto &result = results[i];
        if (i == 0 || result.path != lastPath) {
            lastPath = result.path;
            auto shown = result.path;
            if (auto relative = shown.lexically_relative(root);
                !root.empty() && !relative.empty() &&
                *relative.begin() != "..") {
                shown = relative;
            }
            ret += FString{"\n\n"};
            ret += FString{shown.string(), Palette::statement};
            line += 2;
        }
        auto where = std::to_string(result.line + 1) + ":" +
                     std::to_string(result.begin + 1);
        while (where.size() < 8) {
            where = " " + where;
        }
        ret += FString{"\n"};
        ret += FString{where + "  ", Palette::lineNumbers};
        ++line;
        lineOf[i] = line;
        // The line, with the match highlighted (in characters).
        auto text = FString{result.text};
        for (size_t c = result.begin; c < result.end && c < text.size(); ++c) {
            text.at(c).f = Palette::searchMatch;
        }
        ret += text;
    }
    return ret;
}

ResultsFile::ResultsFile(std::string title,
                         std::vector<SearchResult> results,
                         std::vector<size_t> lineOf)
    : UnsavableFile{std::move(title)}
    , _results{std::move(results)}
    , _lineOf{std::move(lineOf)} {}

std::optional<size_t> ResultsFile::resultAt(size_t line) const {
    auto it = std::find(_lineOf.begin(), _lineOf.end(), line);
    if (it == _lineOf.end()) {
        return std::nullopt;
    }
    return static_cast<size_t>(it - _lineOf.begin());
}

void showResults(std::shared_ptr<IEnvironment> env,
                 const std::string &title,
                 const std::string &header,
                 std::vector<SearchResult> results,
                 const std::filesystem::path &root) {
    auto lineOf = std::vector<size_t>{};
    auto text = formatResults(header, results, root, lineOf);
    // A new search with the same title replaces the view's text, and needs
    // a new file for the new results.
    if (auto old = env->core().files().findReadOnly(title)) {
        env->core().files().close(old);
    }
    showReadOnly(env, title, std::move(text), [&] {
        return std::make_unique<ResultsFile>(
            title, std::move(results), std::move(lineOf));
    });
    // On the first result.
    if (auto *file = resultsFile(env->editor().buffer());
        file && !file->results().empty()) {
        env->editor().cursor(
            Cursor{env->editor().buffer(), 0, file->lineOf(0)});
    }
}

ResultsFile *resultsFile(Buffer &buffer) {
    return dynamic_cast<ResultsFile *>(buffer.file());
}
