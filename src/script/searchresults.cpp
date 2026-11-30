#include "script/searchresults.h"
#include "core/coreenvironment.h"
#include "core/files.h"
#include "script/gitdiff.h"
#include "syntax/palette.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <tuple>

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

void ResultsFile::reset(std::vector<SearchResult> results,
                        std::vector<size_t> lineOf) {
    _results = std::move(results);
    _lineOf = std::move(lineOf);
    _positions.clear();
    current.reset();
}

Position ResultsFile::position(size_t index) const {
    if (index < _positions.size() && _positions[index].buffer()) {
        return _positions[index].pos();
    }
    auto &result = _results.at(index);
    return {result.begin, result.line};
}

void ResultsFile::track(IEnvironment &env) {
    _positions.resize(_results.size());
    for (size_t i = 0; i < _results.size(); ++i) {
        if (_positions[i].buffer()) {
            continue;
        }
        if (auto buffer = env.core().files().find(_results[i].path)) {
            _positions[i] =
                TrackedPosition{*buffer, {_results[i].begin, _results[i].line}};
        }
    }
}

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
        file->track(*env);
        env->editor().cursor(
            Cursor{env->editor().buffer(), 0, file->lineOf(0)});
    }
}

void updateResults(std::shared_ptr<IEnvironment> env,
                   const std::string &title,
                   const std::string &header,
                   std::vector<SearchResult> results,
                   const std::filesystem::path &root,
                   bool show) {
    auto buffer = env->core().files().findReadOnly(title);
    auto *file = buffer ? resultsFile(*buffer) : nullptr;
    if (!file) {
        showResults(env, title, header, std::move(results), root);
        return;
    }
    if (show && &env->editor().buffer() != buffer.get()) {
        // The same search again, after going to a result: back on top.
        env->editor().buffer(buffer);
        env->editor().cursor({*buffer, 0, 0});
        env->mainWindow().jumpList().updatePosition(
            env->editor().shared_from_this());
    }
    auto lineOf = std::vector<size_t>{};
    auto text = formatResults(header, results, root, lineOf);
    // The cursors of the editors showing it stay on their lines.
    auto &editors = env->mainWindow().editors();
    auto lines = std::vector<size_t>{};
    for (auto &editor : editors) {
        lines.push_back(&editor->buffer() == buffer.get() ? editor->cursor().y()
                                                          : 0);
    }
    buffer->clear();
    buffer->history().clear();
    insert(buffer->end(), text);
    buffer->isColorsOld(false);
    buffer->isChanged(false);
    file->reset(std::move(results), std::move(lineOf));
    file->track(*env);
    for (size_t i = 0; i < editors.size(); ++i) {
        auto &editor = *editors[i];
        if (&editor.buffer() == buffer.get()) {
            // Not on a result yet (none had come): the first one.
            if (!file->resultAt(lines[i]) && !file->results().empty()) {
                lines[i] = file->lineOf(0);
            }
            const auto y =
                std::min(lines[i],
                         buffer->lines().empty() ? size_t{0}
                                                 : buffer->lines().size() - 1);
            editor.cursor(Cursor{*buffer, 0, y});
        }
    }
}

std::pair<size_t, size_t> replaceResults(IEnvironment &env,
                                         ResultsFile &file,
                                         const std::string &replacement) {
    auto searcher = file.search ? std::make_optional<Searcher>(
                                      file.search->first, file.search->second)
                                : std::nullopt;
    // Every result at its place now (they follow edits once open).
    file.track(env);
    struct Place {
        size_t index;
        Position position;
    };
    auto byPath = std::map<std::filesystem::path, std::vector<Place>>{};
    for (size_t i = 0; i < file.results().size(); ++i) {
        byPath[file.results()[i].path].push_back({i, file.position(i)});
    }
    auto replaced = size_t{0};
    auto files = size_t{0};
    for (auto &[path, places] : byPath) {
        auto buffer = env.core().files().open(path, &env.fileSystem());
        if (!buffer || (buffer->file() && buffer->file()->isReadOnly())) {
            continue;
        }
        // From the end of the file, so that the earlier places stay right.
        std::sort(places.begin(), places.end(), [](auto &a, auto &b) {
            return std::pair{a.position.y(), a.position.x()} >
                   std::pair{b.position.y(), b.position.x()};
        });
        auto inFile = size_t{0};
        for (auto &place : places) {
            auto &result = file.results()[place.index];
            const auto length = result.end - result.begin;
            const auto y = place.position.y();
            if (y >= buffer->lines().size()) {
                continue;
            }
            const auto line = FString{buffer->lineAt(y)};
            const auto x = place.position.x();
            const auto was = std::string{
                FString{FString{result.text}.substr(result.begin, length)}};
            if (x + length > line.size() ||
                std::string{FString{line.substr(x, length)}} != was) {
                continue; // Changed since the search.
            }
            auto text = replacement;
            if (searcher) {
                const auto lineText = std::string{line};
                text = searcher->replacement(
                    lineText, SearchMatch{y, x, x + length}, replacement);
            }
            ::replace(CursorRange{Cursor{*buffer, x, y},
                                  Cursor{*buffer, x + length, y}},
                      text);
            ++inFile;
        }
        replaced += inFile;
        files += inFile > 0;
    }
    return {replaced, files};
}

std::string wordUnderCursor(Editor &editor) {
    const auto cursor = editor.cursor();
    auto &buffer = editor.buffer();
    if (cursor.y() >= buffer.lines().size()) {
        return {};
    }
    const auto line = std::string{buffer.lineAt(cursor.y())};
    auto isWord = [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c >= 0x80;
    };
    // The byte of the cursor's character (lines are UTF-8).
    auto byte = size_t{0};
    for (size_t chars = 0; byte < line.size() && chars < cursor.x(); ++chars) {
        do {
            ++byte;
        } while (byte < line.size() &&
                 (static_cast<unsigned char>(line[byte]) & 0xC0) == 0x80);
    }
    if (byte >= line.size() || !isWord(line[byte])) {
        return {};
    }
    auto begin = byte;
    while (begin > 0 && isWord(line[begin - 1])) {
        --begin;
    }
    auto end = byte;
    while (end < line.size() && isWord(line[end])) {
        ++end;
    }
    return line.substr(begin, end - begin);
}

std::string lineText(IEnvironment &env,
                     const std::filesystem::path &path,
                     size_t line) {
    if (auto buffer = env.core().files().find(path)) {
        return line < buffer->lines().size() ? std::string{buffer->lineAt(line)}
                                             : std::string{};
    }
    auto file = std::ifstream{path};
    auto text = std::string{};
    for (size_t i = 0; std::getline(file, text); ++i) {
        if (i == line) {
            return text;
        }
    }
    return {};
}

ResultsFile *resultsFile(Buffer &buffer) {
    return dynamic_cast<ResultsFile *>(buffer.file());
}
