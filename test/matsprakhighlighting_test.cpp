// The matsprak tokenizer (src/syntax/matsprakhighlighting.h): keywords,
// types, calls, numbers, strings, characters and nested block comments.
#include "mls-unit-test/unittest.h"
#include "syntax/matsprakhighlighting.h"
#include "syntax/palette.h"
#include <string>
#include <vector>

namespace matsprakhighlighting_test {

/// The text of each token and its format, as "text:format", one a line
std::string tokens(std::vector<std::string> lines) {
    auto ret = std::string{};
    for (auto &token : matsprakTokens(lines)) {
        ret +=
            lines.at(token.line).substr(token.begin, token.end - token.begin) +
            ":" + std::to_string(token.format) + "\n";
    }
    return ret;
}

std::string t(std::string text, FormatType format) {
    return text + ":" + std::to_string(format) + "\n";
}

std::string join(std::vector<std::string> list) {
    auto ret = std::string{};
    for (auto &item : list) {
        ret += item;
    }
    return ret;
}

TEST_SUIT_BEGIN(MatsprakHighlighting)

TEST_CASE("keywords, primitive types and calls") {
    auto found = tokens({"fn main() -> i32 {", "    return f(x);", "}"});
    auto expected = join({
        t("fn", Palette::statement),
        t("main", Palette::identifier),
        t("i32", Palette::type),
        t("return", Palette::statement),
        t("f", Palette::identifier),
    });
    EXPECT_EQ(found, expected);
}

TEST_CASE("capitalized names are types, atoms are constants") {
    auto found = tokens({"let v = Vec<Point>.new(); v.ok = true;"});
    auto expected = join({
        t("let", Palette::statement),
        t("Vec", Palette::type),
        t("Point", Palette::type),
        t("new", Palette::identifier),
        t("true", Palette::constant),
    });
    EXPECT_EQ(found, expected);
}

TEST_CASE("numbers with separators, suffixes and exponents") {
    auto found = tokens({"1'000'000 0xff_u8 2.5e-3 7u64"});
    auto expected = join({
        t("1'000'000", Palette::constant),
        t("0xff_u8", Palette::constant),
        t("2.5e-3", Palette::constant),
        t("7u64", Palette::constant),
    });
    EXPECT_EQ(found, expected);
}

TEST_CASE("strings with escapes and characters") {
    auto found = tokens({R"(println("a \"b\" // c"); let c = '\n';)"});
    auto expected = join({
        t("println", Palette::identifier),
        t(R"("a \"b\" // c")", Palette::string),
        t("let", Palette::statement),
        t(R"('\n')", Palette::string),
    });
    EXPECT_EQ(found, expected);
}

TEST_CASE("line comments and nested block comments over lines") {
    auto found = tokens({"x /* a /* b */ c", "d */ let // e"});
    auto expected = join({
        t("/* a /* b */ c", Palette::comment),
        t("d */", Palette::comment),
        t("let", Palette::statement),
        t("// e", Palette::comment),
    });
    EXPECT_EQ(found, expected);
}

TEST_CASE("non-ASCII letters are part of names") {
    // One char per character: \x80 stands for any non-ASCII character
    auto found = tokens({"let r\x80"
                         "d = sm\x80"
                         "(1);"});
    auto expected = join({
        t("let", Palette::statement),
        t("sm\x80"
          "",
          Palette::identifier),
        t("1", Palette::constant),
    });
    EXPECT_EQ(found, expected);
}

TEST_SUIT_END

} // namespace matsprakhighlighting_test
