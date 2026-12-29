#pragma once

// The language server plugin's work on plain text and JSON, without a
// server or a buffer, so that it is tested on its own.

#include "nlohmann/json.hpp"
#include "text/fstring.h"
#include <cstddef>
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

} // namespace lsptext
