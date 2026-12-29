// The diagnostics an embedding page gives medit (src/embed/pagediagnostics.h):
// lines and columns from 1 become medit's from 0, a missing end is one
// character, and the severity names map to medit's kinds.
#include "embed/pagediagnostics.h"
#include "mls-unit-test/unittest.h"

namespace pagediagnostics_test {

TEST_SUIT_BEGIN(PageDiagnostics)

TEST_CASE("lines and columns from 1 become positions from 0") {
    auto d = toDiagnostic({.line = 3, .column = 5, .message = "oops"});
    EXPECT_EQ(d.range.begin, (Position{4, 2}));
    EXPECT_EQ(d.range.end, (Position{5, 2}));
    EXPECT_EQ(d.message, "oops");
    EXPECT_EQ(d.source, std::string{pageDiagnosticsSource});
}

TEST_CASE("an end on a later line is kept") {
    auto d = toDiagnostic(
        {.line = 1, .column = 2, .endLine = 2, .endColumn = 7, .message = ""});
    EXPECT_EQ(d.range.begin, (Position{1, 0}));
    EXPECT_EQ(d.range.end, (Position{6, 1}));
}

TEST_CASE("an end before the start becomes one character") {
    auto d =
        toDiagnostic({.line = 4, .column = 9, .endLine = 4, .endColumn = 3});
    EXPECT_EQ(d.range.end, (Position{9, 3}));
}

TEST_CASE("zero or negative lines and columns are the first") {
    auto d = toDiagnostic({.line = 0, .column = -4});
    EXPECT_EQ(d.range.begin, (Position{0, 0}));
}

TEST_CASE("severities map to medit's kinds") {
    EXPECT_TRUE(pageDiagnosticType("error") == DiagnosticType::Error);
    EXPECT_TRUE(pageDiagnosticType("warning") == DiagnosticType::Warning);
    EXPECT_TRUE(pageDiagnosticType("note") == DiagnosticType::Note);
    EXPECT_TRUE(pageDiagnosticType("info") == DiagnosticType::Note);
    EXPECT_TRUE(pageDiagnosticType("fatal") == DiagnosticType::Error);
}

TEST_CASE("publishing again replaces only the page's diagnostics") {
    auto diagnostics = Diagnostics{};
    diagnostics.push({.type = DiagnosticType::Note,
                      .source = "git",
                      .message = "kept",
                      .range = {{0, 2}, {0, 2}}});
    diagnostics.publish(pageDiagnosticsSource,
                        toDiagnostics({{.line = 1}, {.line = 2}}));
    diagnostics.publish(pageDiagnosticsSource,
                        toDiagnostics({{.line = 2, .message = "x"}}));
    EXPECT_EQ(diagnostics.list().size(), 2);
    EXPECT_EQ(diagnostics.list().front().message, "x");
}

TEST_SUIT_END

} // namespace pagediagnostics_test
