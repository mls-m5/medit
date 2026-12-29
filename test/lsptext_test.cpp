// The language server plugin's work on text (src/plugin/lsp/lsptext.h):
// positions in characters as byte offsets, formatting edits, the lines of a
// hover note in columns, and members that may be null.
#include "mls-unit-test/unittest.h"
#include "plugin/lsp/lsptext.h"

namespace lsptext_test {

using namespace lsptext;

/// An LSP range's JSON
nlohmann::json range(int line, int character, int endLine, int endCharacter) {
    return {{"start", {{"line", line}, {"character", character}}},
            {"end", {{"line", endLine}, {"character", endCharacter}}}};
}

TEST_SUIT_BEGIN(LspText)

TEST_CASE("a position in characters is the byte offset after wide ones") {
    const auto text = std::string{"åb\nc日d\n"};
    EXPECT_EQ(offsetOf(text, 0, 1), 2);
    EXPECT_EQ(offsetOf(text, 1, 0), 4);
    EXPECT_EQ(offsetOf(text, 1, 2), 8);
    EXPECT_EQ(offsetOf(text, 0, 10), 3); // At most the line's end
}

TEST_CASE("formatting edits apply from the end, in the original's positions") {
    const auto edits = nlohmann::json::array({
        {{"range", range(0, 0, 0, 2)}, {"newText", "    "}},
        {{"range", range(1, 1, 1, 2)}, {"newText", "X"}},
    });
    EXPECT_EQ(applyEdits("  a\nbcd\n", edits), "    a\nbXd\n");
}

TEST_CASE("an edit without a whole range is left out") {
    const auto edits = nlohmann::json::array({
        {{"range", {{"start", {{"line", 0}, {"character", 0}}}}},
         {"newText", "x"}},
        {{"range", nullptr}, {"newText", "y"}},
        {{"newText", "z"}},
    });
    EXPECT_EQ(applyEdits("abc\n", edits), "abc\n");
}

TEST_CASE("a parameter's offsets in characters are bytes in the label") {
    const auto label = std::string{"fö(int å)"};
    EXPECT_EQ(byteOfCharacter(label, 0), 0);
    EXPECT_EQ(byteOfCharacter(label, 3), 4);
    EXPECT_EQ(byteOfCharacter(label, 9), label.size());
    EXPECT_EQ(byteOfCharacter(label, 10), std::string::npos);
}

TEST_CASE("numbers that are null or missing are the fallback") {
    const auto json = nlohmann::json{{"a", 3}, {"b", nullptr}, {"c", "4"}};
    EXPECT_EQ(numberMember(json, "a", -1), 3);
    EXPECT_EQ(numberMember(json, "b", -1), -1);
    EXPECT_EQ(numberMember(json, "c", -1), -1);
    EXPECT_EQ(numberMember(json, "d", -1), -1);
    EXPECT_EQ(numberMember(nullptr, "a", -1), -1);
    EXPECT_EQ(stringMember(json, "c"), "4");
    EXPECT_EQ(stringMember(json, "a"), "");
}

TEST_CASE("a note's text is wrapped in columns, its code blocks are not") {
    // Each of 日本 and 語の is four columns wide
    auto lines = markdownLines("```\nint f(int a, int b);\n```\n日本 語の", 5);
    EXPECT_EQ(lines.size(), 3);
    EXPECT_EQ(std::string{lines.at(0)}, "int f(int a, int b);");
    EXPECT_EQ(lines.at(1).size(), 2);
    EXPECT_EQ(lines.at(2).size(), 2);
}

TEST_CASE("hover contents of each kind are their text") {
    EXPECT_EQ(markupText("plain"), "plain");
    EXPECT_EQ(markupText({{"kind", "markdown"}, {"value", "**x**"}}), "**x**");
}

TEST_CASE("clangd's member completion on a pointer replaces the dot") {
    auto item = completionItem(nlohmann::json::parse(R"({
        "detail": "int", "filterText": "length", "insertText": "->length",
        "insertTextFormat": 1, "kind": 2, "label": " length() const",
        "sortText": "4114dedflength",
        "textEdit": {"newText": "->length",
                     "range": {"start": {"character": 5, "line": 11},
                               "end": {"character": 8, "line": 11}}}})"));
    EXPECT_EQ(item.name, "length() const");
    EXPECT_EQ(item.kind, "fn");
    EXPECT_EQ(item.edit.text, "->length");
    EXPECT_TRUE(item.edit.range.has_value());
    EXPECT_EQ(item.edit.range->begin, (Position{5, 11}));
    EXPECT_EQ(item.lowerCaseText, "length");
    EXPECT_EQ(std::string{item.description}, "int");
}

TEST_CASE("an item that adds an #include says so, and keeps the edit") {
    auto item = completionItem(nlohmann::json::parse(R"({
        "label": "•vector", "kind": 7, "detail": "class",
        "insertText": "vector", "insertTextFormat": 2,
        "additionalTextEdits": [{"newText": "#include <vector>\n",
            "range": {"start": {"character": 0, "line": 1},
                      "end": {"character": 0, "line": 1}}}]})"));
    EXPECT_EQ(item.name, "vector");
    EXPECT_EQ(item.kind, "cls");
    EXPECT_FALSE(item.edit.range.has_value());
    EXPECT_EQ(item.additionalEdits.size(), 1);
    EXPECT_EQ(std::string{item.description}, "class  +<vector>");
}

TEST_CASE("an item of its label alone, of an unknown kind") {
    auto item = completionItem(nlohmann::json::parse(R"({"label": "x"})"));
    EXPECT_EQ(item.name, "x");
    EXPECT_EQ(item.edit.text, "x");
    EXPECT_EQ(item.kind, "");
}

TEST_CASE("code actions: the preferred first, then quick fixes") {
    auto actions = codeActions(nlohmann::json::parse(R"([
        {"title": "Extract to variable", "kind": "refactor.extract",
         "command": {"title": "x", "command": "clangd.applyTweak",
                     "arguments": [1]}},
        {"title": "add ';'", "kind": "quickfix",
         "edit": {"changes": {}}},
        {"title": "change '.' to '->'", "kind": "quickfix",
         "isPreferred": true, "edit": {"changes": {}}},
        {"title": "a bare command", "command": "clangd.applyFix"},
        {"title": "nothing to do", "kind": "quickfix"}
    ])"));
    EXPECT_EQ(actions.size(), 4);
    EXPECT_EQ(actions.at(0).title, "change '.' to '->'");
    EXPECT_EQ(actions.at(1).title, "add ';'");
    EXPECT_EQ(actions.at(2).title, "Extract to variable");
    EXPECT_TRUE(actions.at(2).command.is_object());
    EXPECT_EQ(actions.at(3).command["command"].get<std::string>(),
              "clangd.applyFix");
}

TEST_CASE("a workspace edit's changes, also as document changes") {
    auto edit = nlohmann::json::parse(R"({
        "changes": {"file:///a.cpp": [{"newText": "->",
            "range": {"start": {"line": 11, "character": 5},
                      "end": {"line": 11, "character": 6}}}]},
        "documentChanges": [
            {"textDocument": {"uri": "file:///b.cpp", "version": 2},
             "edits": [{"newText": "x", "range": {
                 "start": {"line": 0, "character": 0},
                 "end": {"line": 0, "character": 1}}}]},
            {"kind": "create", "uri": "file:///c.cpp"}]})");
    auto changes = workspaceChanges(edit, [](const std::string &uri) {
        return std::filesystem::path{uri.substr(7)};
    });
    EXPECT_EQ(changes.changes.size(), 2);
    EXPECT_EQ(changes["/a.cpp"].changes.size(), 1);
    EXPECT_EQ(changes["/a.cpp"].changes.at(0).newText, "->");
    EXPECT_EQ(changes["/a.cpp"].changes.at(0).begin, (Position{5, 11}));
    EXPECT_EQ(changes["/b.cpp"].changes.at(0).end, (Position{1, 0}));
}

TEST_CASE("a diagnostic goes back to the server as it came") {
    auto json = lspDiagnostic({.type = DiagnosticType::Warning,
                               .source = "clangd",
                               .message = "m",
                               .range = {{5, 11}, {6, 11}}});
    EXPECT_EQ(json["range"]["start"]["character"].get<int>(), 5);
    EXPECT_EQ(json["range"]["end"]["line"].get<int>(), 11);
    EXPECT_EQ(json["severity"].get<int>(), 2);
    EXPECT_EQ(json["message"].get<std::string>(), "m");
}

TEST_SUIT_END

} // namespace lsptext_test
