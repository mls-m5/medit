#include "mls-unit-test/unittest.h"
#include "text/search.h"
#include <ostream>
#include <string>
#include <vector>

inline std::ostream &operator<<(std::ostream &stream, const SearchMatch &m) {
    return stream << m.line << ":" << m.begin << "-" << m.end;
}

namespace search_test {

std::vector<SearchMatch> find(std::string_view text,
                              std::string_view query,
                              SearchOptions options = {}) {
    auto error = std::string{};
    return findAll(text, query, options, 1000, error);
}

} // namespace search_test

TEST_SUIT_BEGIN(Search)

TEST_CASE("plain text is found on every line, without case by default") {
    using search_test::find;
    const auto matches = find("Draw it\nno\nredraw DRAW", "draw");
    ASSERT_EQ(matches.size(), 3u);
    EXPECT_EQ(matches.at(0), (SearchMatch{0, 0, 4}));
    EXPECT_EQ(matches.at(1), (SearchMatch{2, 2, 6}));
    EXPECT_EQ(matches.at(2), (SearchMatch{2, 7, 11}));

    auto options = SearchOptions{};
    options.matchCase = true;
    EXPECT_EQ(find("Draw draw", "draw", options).size(), 1u);
}

TEST_CASE("positions are characters, and case folds beyond ASCII") {
    using search_test::find;
    // "å" is two bytes: the match starts at character 2, not byte 3.
    const auto matches = find("åå ÅÄÖ", "åäö");
    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches.at(0), (SearchMatch{0, 3, 6}));
    EXPECT_EQ(find("ПРИВЕТ", "привет").size(), 1u);
}

TEST_CASE("whole words are not found inside words") {
    using search_test::find;
    auto options = SearchOptions{};
    options.wholeWord = true;
    const auto matches =
        find("draw redraw draw_ (draw) drawå", "draw", options);
    ASSERT_EQ(matches.size(), 2u);
    EXPECT_EQ(matches.at(0).begin, 0u);
    EXPECT_EQ(matches.at(1).begin, 19u);
}

TEST_CASE("regular expressions, also with case and whole words") {
    using search_test::find;
    auto options = SearchOptions{};
    options.regex = true;
    const auto matches = find("x1 y22 Z333", "[a-z]\\d+", options);
    ASSERT_EQ(matches.size(), 3u);
    EXPECT_EQ(matches.at(2), (SearchMatch{0, 7, 11}));

    options.matchCase = true;
    EXPECT_EQ(find("x1 y22 Z333", "[a-z]\\d+", options).size(), 2u);

    options.matchCase = false;
    options.wholeWord = true;
    EXPECT_EQ(find("ab abc ab", "ab", options).size(), 2u);

    // å is a letter: no word boundary before x.
    EXPECT_EQ(find("åx", "x", options).size(), 0u);

    // Characters, not bytes, after a two-byte character.
    options.wholeWord = false;
    EXPECT_EQ(find("åx", "x", options).at(0).begin, 1u);
}

TEST_CASE("an invalid regex says why and finds nothing") {
    auto options = SearchOptions{};
    options.regex = true;
    auto error = std::string{};
    const auto matches = findAll("a(b", "(", options, 100, error);
    EXPECT_EQ(matches.size(), 0u);
    EXPECT_NE(error, "");
}

TEST_CASE("an empty regex match moves on, and the limit is kept") {
    using search_test::find;
    auto options = SearchOptions{};
    options.regex = true;
    // "x*" matches the empty string everywhere: one per position, no loop.
    EXPECT_EQ(find("ab", "x*", options).size(), 3u);
    auto error = std::string{};
    EXPECT_EQ(findAll("a a a a", "a", {}, 2, error).size(), 2u);
    EXPECT_EQ(search_test::find("abc", "").size(), 0u);
}

TEST_CASE("a replacement fills in the regex's groups") {
    auto options = SearchOptions{};
    options.regex = true;
    const auto searcher = Searcher{"(\\w+)=(\\d+)", options};
    const auto line = std::string{"å a=1, bb=22"};
    const auto matches = searcher.findAll(line);
    ASSERT_EQ(matches.size(), 2u);
    EXPECT_EQ(searcher.replacement(line, matches.at(1), "$2:$1 ($0) $$"),
              "22:bb (bb=22) $");
    // Plain text is replaced as it is.
    const auto plain = Searcher{"a", {}};
    EXPECT_EQ(plain.replacement("a", {0, 0, 1}, "$1"), "$1");
}

TEST_SUIT_END
