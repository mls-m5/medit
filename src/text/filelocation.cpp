#include "text/filelocation.h"
#include <cctype>
#include <utility>

namespace {

/// A ":<number>" at the end of text[0, end): where the colon is, and the
/// number.
std::optional<std::pair<size_t, size_t>> numberSuffix(const std::string &text,
                                                      size_t end) {
    auto digits = end;
    while (digits > 0 &&
           std::isdigit(static_cast<unsigned char>(text[digits - 1]))) {
        --digits;
    }
    if (digits == end || digits == 0 || text[digits - 1] != ':' ||
        end - digits > 9) {
        return std::nullopt;
    }
    return std::pair{
        digits - 1,
        static_cast<size_t>(std::stoul(text.substr(digits, end - digits)))};
}

std::optional<size_t> positive(size_t n) {
    return n ? std::optional{n} : std::nullopt;
}

} // namespace

LineSuffix splitLineSuffix(const std::string &text) {
    auto end = text.size();
    while (end > 0 && text[end - 1] == '\n') {
        --end; // The field's last newline.
    }
    auto last = numberSuffix(text, end);
    if (!last) {
        return {text, std::nullopt, std::nullopt};
    }
    // main.cpp:120:5 or main.cpp:120
    if (auto first = numberSuffix(text, last->first)) {
        return {text.substr(0, first->first),
                positive(first->second),
                positive(last->second)};
    }
    return {text.substr(0, last->first), positive(last->second), std::nullopt};
}

std::optional<LineSuffix> fileLocationAt(std::string_view line, size_t column) {
    // The word under the column: up to blanks, quotes and brackets.
    auto isPart = [](char c) {
        return !std::isspace(static_cast<unsigned char>(c)) && c != '"' &&
               c != '\'' && c != '(' && c != ')' && c != '[' && c != ']' &&
               c != '<' && c != '>' && c != ',';
    };
    if (column >= line.size() || !isPart(line[column])) {
        return std::nullopt;
    }
    auto begin = column;
    while (begin > 0 && isPart(line[begin - 1])) {
        --begin;
    }
    auto end = column;
    while (end < line.size() && isPart(line[end])) {
        ++end;
    }
    auto word = std::string{line.substr(begin, end - begin)};
    // "main.cpp:120:5:" as compilers end it.
    while (!word.empty() && (word.back() == ':' || word.back() == '.')) {
        word.pop_back();
    }
    auto where = splitLineSuffix(word);
    if (!where.line || where.text.empty()) {
        return std::nullopt;
    }
    return where;
}
