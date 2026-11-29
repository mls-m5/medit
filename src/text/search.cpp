#include "text/search.h"
#include <algorithm>

#ifdef MEDIT_HAS_PCRE2
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#else
#include <regex>
#endif

namespace {

/// The code points of UTF-8 `text`, and where each starts in it (with one
/// more for the end). Invalid bytes count as one character each.
void decodeUtf8(std::string_view text,
                std::u32string &codePoints,
                std::vector<size_t> &starts) {
    codePoints.clear();
    starts.clear();
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        auto length = size_t{1};
        auto value = char32_t{c};
        if (c >= 0xF0) {
            length = 4;
            value = c & 0x07;
        }
        else if (c >= 0xE0) {
            length = 3;
            value = c & 0x0F;
        }
        else if (c >= 0xC0) {
            length = 2;
            value = c & 0x1F;
        }
        if (i + length > text.size()) {
            length = 1;
            value = c;
        }
        for (size_t j = 1; j < length; ++j) {
            value =
                (value << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3F);
        }
        starts.push_back(i);
        codePoints.push_back(value);
        i += length;
    }
    starts.push_back(text.size());
}

/// Lower case, for matching without case: ASCII, Latin-1, Latin Extended-A,
/// Greek and Cyrillic. Not the locale's (tests run in the C locale).
char32_t foldCase(char32_t c) {
    if (c >= 'A' && c <= 'Z') {
        return c + 32;
    }
    if (c < 0xC0) {
        return c;
    }
    if (c <= 0xDE && c != 0xD7) { // À-Þ, not ×
        return c + 32;
    }
    if (c >= 0x100 && c <= 0x17F) { // Latin Extended-A: pairs
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) {
            return (c % 2) ? c + 1 : c;
        }
        return (c % 2) ? c : c + 1;
    }
    if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) { // Greek capitals
        return c + 32;
    }
    if (c >= 0x410 && c <= 0x42F) { // Cyrillic А-Я
        return c + 32;
    }
    if (c >= 0x400 && c <= 0x40F) { // Ѐ-Џ
        return c + 80;
    }
    return c;
}

bool isWordCharacter(char32_t c) {
    return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c != 0xD7 && c != 0xF7);
}

/// Whether [begin, end) in `codePoints` is not inside a word.
bool isWholeWord(const std::u32string &codePoints, size_t begin, size_t end) {
    const auto before = begin > 0 && isWordCharacter(codePoints[begin - 1]);
    const auto after =
        end < codePoints.size() && isWordCharacter(codePoints[end]);
    return !before && !after;
}

/// The character at byte `offset`, from `starts` (see decodeUtf8).
size_t characterAt(const std::vector<size_t> &starts, size_t offset) {
    return static_cast<size_t>(
        std::lower_bound(starts.begin(), starts.end(), offset) -
        starts.begin());
}

} // namespace

#ifdef MEDIT_HAS_PCRE2

struct Searcher::Regex {
    pcre2_code *code = nullptr;
    pcre2_match_data *data = nullptr;

    ~Regex() {
        if (data) {
            pcre2_match_data_free(data);
        }
        if (code) {
            pcre2_code_free(code);
        }
    }
};

#else

struct Searcher::Regex {
    std::regex regex;
};

#endif

Searcher::Searcher(std::string_view query, SearchOptions options)
    : _options{options} {
    if (query.empty()) {
        return;
    }
    if (!options.regex) {
        auto starts = std::vector<size_t>{};
        decodeUtf8(query, _query, starts);
        if (!options.matchCase) {
            for (auto &c : _query) {
                c = foldCase(c);
            }
        }
        return;
    }

    auto pattern = std::string{query};
    if (options.wholeWord) {
        pattern = "\\b(?:" + pattern + ")\\b";
    }
    _regex = std::make_unique<Regex>();
#ifdef MEDIT_HAS_PCRE2
    auto errorCode = 0;
    auto errorOffset = PCRE2_SIZE{};
    const auto flags =
        PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF |
        (options.matchCase ? 0u : static_cast<uint32_t>(PCRE2_CASELESS));
    _regex->code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()),
                                 pattern.size(),
                                 flags,
                                 &errorCode,
                                 &errorOffset,
                                 nullptr);
    if (!_regex->code) {
        PCRE2_UCHAR message[256];
        pcre2_get_error_message(errorCode, message, sizeof(message));
        _error = reinterpret_cast<const char *>(message);
        _regex.reset();
        return;
    }
    _regex->data = pcre2_match_data_create_from_pattern(_regex->code, nullptr);
#else
    try {
        auto flags = std::regex::ECMAScript;
        if (!options.matchCase) {
            flags |= std::regex::icase;
        }
        _regex->regex = std::regex{pattern, flags};
    }
    catch (std::regex_error &e) {
        _error = e.what();
        _regex.reset();
    }
#endif
}

Searcher::~Searcher() = default;
Searcher::Searcher(Searcher &&) noexcept = default;
Searcher &Searcher::operator=(Searcher &&) noexcept = default;

bool Searcher::valid() const {
    return _error.empty() && (_regex || !_query.empty());
}

void Searcher::findInLine(std::string_view line,
                          size_t lineIndex,
                          std::vector<SearchMatch> &out,
                          size_t limit) const {
    if (!valid() || out.size() >= limit) {
        return;
    }
    auto codePoints = std::u32string{};
    auto starts = std::vector<size_t>{};
    decodeUtf8(line, codePoints, starts);

    if (!_regex) {
        auto text = codePoints;
        if (!_options.matchCase) {
            for (auto &c : text) {
                c = foldCase(c);
            }
        }
        for (auto at = text.find(_query); at != std::u32string::npos;
             at = text.find(_query, at + 1)) {
            const auto end = at + _query.size();
            if (_options.wholeWord && !isWholeWord(codePoints, at, end)) {
                continue;
            }
            out.push_back({lineIndex, at, end});
            if (out.size() >= limit) {
                return;
            }
            at = end - 1; // Not overlapping
        }
        return;
    }

#ifdef MEDIT_HAS_PCRE2
    auto offset = PCRE2_SIZE{0};
    while (offset <= line.size()) {
        const auto result =
            pcre2_match(_regex->code,
                        reinterpret_cast<PCRE2_SPTR>(line.data()),
                        line.size(),
                        offset,
                        0,
                        _regex->data,
                        nullptr);
        if (result < 0) {
            return; // No more (or an error: nothing to show)
        }
        const auto *vector = pcre2_get_ovector_pointer(_regex->data);
        const auto begin = vector[0];
        const auto end = vector[1];
        out.push_back(
            {lineIndex, characterAt(starts, begin), characterAt(starts, end)});
        if (out.size() >= limit) {
            return;
        }
        if (end > begin) {
            offset = end;
        }
        else { // An empty match: on to the next character.
            const auto next = characterAt(starts, begin) + 1;
            if (next >= starts.size()) {
                return;
            }
            offset = starts[next];
        }
    }
#else
    const auto text = std::string{line};
    for (auto it =
             std::sregex_iterator{text.begin(), text.end(), _regex->regex};
         it != std::sregex_iterator{};
         ++it) {
        const auto begin = static_cast<size_t>(it->position());
        const auto end = begin + static_cast<size_t>(it->length());
        out.push_back(
            {lineIndex, characterAt(starts, begin), characterAt(starts, end)});
        if (out.size() >= limit) {
            return;
        }
    }
#endif
}

std::string Searcher::replacement(std::string_view line,
                                  const SearchMatch &match,
                                  std::string_view replacement) const {
    if (!_regex) {
        return std::string{replacement};
    }
    auto codePoints = std::u32string{};
    auto starts = std::vector<size_t>{};
    decodeUtf8(line, codePoints, starts);
    const auto begin = starts.at(std::min(match.begin, starts.size() - 1));
    // The groups of the match, as byte ranges in `line`.
    auto groups = std::vector<std::string_view>{};
#ifdef MEDIT_HAS_PCRE2
    const auto result = pcre2_match(_regex->code,
                                    reinterpret_cast<PCRE2_SPTR>(line.data()),
                                    line.size(),
                                    begin,
                                    PCRE2_ANCHORED,
                                    _regex->data,
                                    nullptr);
    if (result > 0) {
        const auto *vector = pcre2_get_ovector_pointer(_regex->data);
        for (int i = 0; i < result; ++i) {
            if (vector[2 * i] == PCRE2_UNSET) {
                groups.emplace_back();
                continue;
            }
            groups.push_back(
                line.substr(vector[2 * i], vector[2 * i + 1] - vector[2 * i]));
        }
    }
#else
    const auto text = std::string{line};
    auto found = std::smatch{};
    if (std::regex_search(text.begin() + static_cast<long>(begin),
                          text.end(),
                          found,
                          _regex->regex,
                          std::regex_constants::match_continuous)) {
        for (size_t i = 0; i < found.size(); ++i) {
            const auto at = static_cast<size_t>(found[i].first - text.begin());
            groups.push_back(line.substr(at, found[i].length()));
        }
    }
#endif
    auto ret = std::string{};
    for (size_t i = 0; i < replacement.size(); ++i) {
        const auto c = replacement[i];
        if (c == '$' && i + 1 < replacement.size()) {
            const auto next = replacement[i + 1];
            if (next == '$') {
                ret += '$';
                ++i;
                continue;
            }
            if (next >= '0' && next <= '9') {
                const auto group = static_cast<size_t>(next - '0');
                if (group < groups.size()) {
                    ret += groups[group];
                }
                ++i;
                continue;
            }
        }
        ret += c;
    }
    return ret;
}

std::vector<SearchMatch> Searcher::findAll(std::string_view text,
                                           size_t limit) const {
    auto ret = std::vector<SearchMatch>{};
    auto lineIndex = size_t{0};
    while (true) {
        const auto end = text.find('\n');
        findInLine(text.substr(0, end), lineIndex, ret, limit);
        if (end == std::string_view::npos || ret.size() >= limit) {
            break;
        }
        text.remove_prefix(end + 1);
        ++lineIndex;
    }
    return ret;
}

std::vector<SearchMatch> findAll(std::string_view text,
                                 std::string_view query,
                                 const SearchOptions &options,
                                 size_t limit,
                                 std::string &error) {
    auto searcher = Searcher{query, options};
    error = searcher.error();
    return searcher.findAll(text, limit);
}
