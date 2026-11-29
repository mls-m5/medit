#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "syntax/palette.h"
#include "text/annotations.h"
#include "text/buffer.h"
#include "views/editor.h"
#include <map>
#include <memory>
#include <string>

namespace annotations_test {

void annotate(Buffer &buffer,
              DiagnosticType type,
              size_t line,
              std::string message = "msg",
              std::string source = "test") {
    buffer.diagnostics().push({
        .type = type,
        .source = std::move(source),
        .message = std::move(message),
        .range = {{0, line}, {0, line}},
    });
}

/// What was drawn at each (x, y), as the last draw there left it.
std::map<std::pair<size_t, size_t>, FString> draw(Editor &editor) {
    auto screen = MockScreen{};
    auto drawn = std::map<std::pair<size_t, size_t>, FString>{};
    screen.mock_draw_3.nice();
    screen.mock_draw_3.onCall([&](size_t x, size_t y, FStringView text) {
        drawn[std::pair{x, y}] = FString{text};
    });
    editor.draw(screen);
    return drawn;
}

FString at(std::map<std::pair<size_t, size_t>, FString> &drawn,
           size_t x,
           size_t y) {
    return drawn[std::pair{x, y}];
}

} // namespace annotations_test

TEST_SUIT_BEGIN(Annotations)

TEST_CASE("each line shows the sign of its most important annotation") {
    using namespace annotations_test;
    auto buffer = std::make_shared<Buffer>(FString{"a\nb\nc\nd\n"});
    annotate(*buffer, DiagnosticType::Error, 0, "bad");
    annotate(*buffer, DiagnosticType::Breakpoint, 0, "breakpoint");
    annotate(*buffer, DiagnosticType::Warning, 1, "careful");
    annotate(*buffer, DiagnosticType::RunningPosition, 2, "");
    auto editor = Editor{nullptr, buffer};
    editor.showLines(true);
    editor.width(40);
    editor.height(5);
    auto drawn = draw(editor);

    // The sign column is x 0, before the numbers.
    EXPECT_EQ(static_cast<std::string>(at(drawn, 0, 0)), "●"); // Over the error
    EXPECT_TRUE(at(drawn, 0, 0).front().f == Palette::signBreakpoint);
    EXPECT_EQ(static_cast<std::string>(at(drawn, 0, 1)), "▲");
    EXPECT_EQ(static_cast<std::string>(at(drawn, 0, 2)), "▶");
    EXPECT_NE(static_cast<std::string>(at(drawn, 0, 3)), "▶");
    // The debugger's line: the text in the running line's color.
    const auto textX = editor.bufferView().numberWidth();
    EXPECT_TRUE(at(drawn, textX, 2).front().f == Palette::runningLine);
    // A breakpoint's message is not written after the line; a warning's is.
    auto row0 = std::string{};
    auto row1 = std::string{};
    for (auto &[at, text] : drawn) {
        if (at.second == 0) {
            row0 += static_cast<std::string>(text);
        }
        if (at.second == 1) {
            row1 += static_cast<std::string>(text);
        }
    }
    EXPECT_EQ(row0.find("breakpoint"), std::string::npos);
    EXPECT_NE(row1.find("careful"), std::string::npos);

    editor.bufferView().asciiSigns(true);
    drawn = draw(editor);
    EXPECT_EQ(static_cast<std::string>(at(drawn, 0, 0)), "B");
}

TEST_CASE("a plugin's kind is found by its source") {
    using namespace annotations_test;
    auto kind = AnnotationKind{};
    kind.sign = "+";
    kind.priority = 5;
    registerAnnotationKind("annotations_test", kind);
    auto buffer = Buffer{};
    annotate(buffer, DiagnosticType::Note, 0, "x", "annotations_test");
    annotate(buffer, DiagnosticType::Note, 0, "y", "other");
    EXPECT_EQ(annotationKind(buffer.diagnostics().list().at(0)).sign, "+");
    EXPECT_EQ(annotationKind(buffer.diagnostics().list().at(1)).sign, "·");
    // The note (10) goes before the registered kind (5).
    EXPECT_EQ(topAnnotation(buffer.diagnostics(), 0)->message, "y");
    EXPECT_EQ(topAnnotation(buffer.diagnostics(), 1), nullptr);
}

TEST_SUIT_END
