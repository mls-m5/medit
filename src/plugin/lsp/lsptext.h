#pragma once

// The language server plugin's work on plain text and JSON, without a
// server or a buffer, so that it is tested on its own.

#include "completion/icompletionsource.h"
#include "nlohmann/json.hpp"
#include "text/changes.h"
#include "text/diagnostics.h"
#include "text/fstring.h"
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lsptext {

/// A string member, or empty if it is missing or not a string
std::string stringMember(const nlohmann::json &json, const char *name);

/// A number member, or `fallback` if it is missing, null (LSP allows that
/// for some) or not a number
long numberMember(const nlohmann::json &json, const char *name, long fallback);

/// The byte where character `characters` of a UTF-8 text starts, npos past
/// its end (the label offsets of a signature's parameters are in
/// characters, as medit asks for utf-32 positions)
size_t byteOfCharacter(std::string_view text, size_t characters);

/// Hover contents (MarkupContent, a MarkedString or a list of them) as text
std::string markupText(const nlohmann::json &contents);

/// Markdown as the lines of a note: code blocks as they are, the text
/// between them wrapped to `width` columns and dimmed, one blank line at
/// most
std::vector<FString> markdownLines(std::string_view markdown, size_t width);

/// The byte offset of an LSP position (line, character in UTF-32) in `text`
size_t offsetOf(std::string_view text, size_t line, size_t character);

/// `text` with a list of TextEdits applied (as textDocument/formatting
/// gives them: not overlapping, positions in the original text). An edit
/// without a whole range is left out.
std::string applyEdits(std::string text, const nlohmann::json &edits);

/// A snippet's text without its fields' markers ($1, ${2:name}, $0)
std::string withoutSnippetFields(std::string_view snippet);

/// A CompletionItemKind as the three letters the completion list shows
/// ("fn", "var", "cls"...), empty for those it does not name
std::string completionKind(long kind);

/// An LSP Range (positions in characters) as medit's, if it is one
std::optional<ICompletionSource::TextEdit::Range> lspRange(
    const nlohmann::json &range);

/// A CompletionItem as medit's: the label without clangd's leading space or
/// bullet, the text (from textEdit with its range, insertText or the
/// label; snippet fields removed), the kind, and the additional edits (an
/// #include added is said in the description, "+<vector>")
ICompletionSource::CompletionItem completionItem(const nlohmann::json &item);

/// A fix or refactoring a server offers (a CodeAction, or a bare Command)
struct CodeAction {
    std::string title;
    std::string kind; ///< "quickfix", "refactor.extract"... or empty
    bool preferred = false;
    nlohmann::json edit; ///< A WorkspaceEdit, or null
    nlohmann::json
        command; ///< A Command ({title, command, arguments}), or null
};

/// textDocument/codeAction's answer: the preferred first, then the quick
/// fixes, then the rest, each group in the server's order. Those without
/// an edit or a command are left out.
std::vector<CodeAction> codeActions(const nlohmann::json &result);

/// A WorkspaceEdit's text edits (`changes`, or `documentChanges`' text
/// document edits; creating, renaming and deleting files are left out), for
/// the files `file` names from their URIs
Changes workspaceChanges(
    const nlohmann::json &edit,
    const std::function<std::filesystem::path(const std::string &)> &file);

/// One of medit's diagnostics as an LSP Diagnostic (for a code action's
/// context, by which clangd finds its fixes)
nlohmann::json lspDiagnostic(const Diagnostics::Diagnostic &diagnostic);

} // namespace lsptext
