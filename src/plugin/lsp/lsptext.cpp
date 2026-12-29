#include "lsptext.h"
#include "syntax/palette.h"
#include "text/displaycolumns.h"
#include "text/utf8caseconversion.h"
#include <algorithm>

namespace lsptext {

std::string stringMember(const nlohmann::json &json, const char *name) {
    if (auto it = json.find(name); it != json.end() && it->is_string()) {
        return it->get<std::string>();
    }
    return {};
}

/// A number member, or `fallback` if it is missing, null (LSP allows that
/// for some) or not a number
long numberMember(const nlohmann::json &json, const char *name, long fallback) {
    if (auto it = json.find(name); it != json.end() && it->is_number()) {
        return it->get<long>();
    }
    return fallback;
}

/// The byte where character `characters` of a UTF-8 text starts (the label
/// offsets of a signature's parameters are in characters, as medit asks
/// for utf-32 positions)
size_t byteOfCharacter(std::string_view text, size_t characters) {
    auto byte = size_t{0};
    for (; byte < text.size() && characters > 0; ++byte) {
        const auto next = byte + 1;
        if (next >= text.size() ||
            (static_cast<unsigned char>(text[next]) & 0xC0) != 0x80) {
            --characters;
        }
    }
    return characters == 0 ? byte : std::string_view::npos;
}

/// Hover contents (MarkupContent, a MarkedString or a list of them) as text
std::string markupText(const nlohmann::json &contents) {
    if (contents.is_string()) {
        return contents.get<std::string>();
    }
    if (contents.is_array()) {
        auto ret = std::string{};
        for (auto &part : contents) {
            if (!ret.empty()) {
                ret += "\n\n";
            }
            ret += markupText(part);
        }
        return ret;
    }
    if (contents.is_object()) {
        auto value = stringMember(contents, "value");
        if (contents.contains("language")) {
            return "```\n" + value + "\n```"; // A MarkedString: code
        }
        return value;
    }
    return {};
}

/// Markdown as the lines of a note: code blocks as they are, the text
/// between them wrapped to `width` and dimmed, one blank line at most
std::vector<FString> markdownLines(std::string_view markdown, size_t width) {
    auto columns = [](std::string_view text) {
        return textColumns(FString{std::string{text}});
    };
    auto ret = std::vector<FString>{};
    auto code = false;
    auto blank = false;
    auto add = [&](std::string text, FormatType format) {
        if (text.empty()) {
            blank = !ret.empty();
            return;
        }
        if (blank) {
            ret.emplace_back();
            blank = false;
        }
        ret.push_back(FString{text, format});
    };
    while (!markdown.empty()) {
        const auto end = markdown.find('\n');
        auto line = std::string{markdown.substr(0, end)};
        markdown = end == std::string_view::npos ? std::string_view{}
                                                 : markdown.substr(end + 1);
        if (line.starts_with("```")) {
            code = !code;
            continue;
        }
        if (code) {
            add(line, Palette::standard);
            continue;
        }
        // Words to the width (in columns: a wide character takes two);
        // `code` marks left as they are
        auto rest = std::string_view{line};
        auto current = std::string{};
        while (!rest.empty()) {
            const auto space = rest.find(' ');
            const auto word = rest.substr(0, space);
            rest = space == std::string_view::npos ? std::string_view{}
                                                   : rest.substr(space + 1);
            if (!current.empty() &&
                columns(current) + 1 + columns(word) > width) {
                add(current, Palette::comment);
                current.clear();
            }
            if (!current.empty()) {
                current += ' ';
            }
            current += word;
        }
        add(current, Palette::comment);
    }
    return ret;
}

/// The byte offset of an LSP position (line, character in UTF-32) in `text`
size_t offsetOf(std::string_view text, size_t line, size_t character) {
    auto offset = size_t{0};
    for (size_t i = 0; i < line && offset < text.size(); ++i) {
        const auto end = text.find('\n', offset);
        offset = end == std::string_view::npos ? text.size() : end + 1;
    }
    for (size_t i = 0;
         i < character && offset < text.size() && text[offset] != '\n';
         ++i) {
        ++offset;
        while (offset < text.size() &&
               (static_cast<unsigned char>(text[offset]) & 0xC0) == 0x80) {
            ++offset; // The rest of the character's bytes
        }
    }
    return offset;
}

/// `text` with a list of TextEdits applied (as textDocument/formatting
/// gives them: not overlapping, positions in the original text)
std::string applyEdits(std::string text, const nlohmann::json &edits) {
    struct Edit {
        size_t begin;
        size_t end;
        std::string newText;
    };
    auto list = std::vector<Edit>{};
    for (auto &edit : edits) {
        if (!edit.is_object() || !edit.contains("range")) {
            continue;
        }
        const auto &range = edit["range"];
        auto position = [&](const char *name) {
            auto at = range.find(name);
            if (at == range.end()) {
                return std::string::npos;
            }
            return offsetOf(text,
                            std::max(numberMember(*at, "line", 0), 0L),
                            std::max(numberMember(*at, "character", 0), 0L));
        };
        list.push_back({position("start"),
                        position("end"),
                        stringMember(edit, "newText")});
    }
    // From the end, so the offsets before stay right
    std::stable_sort(list.begin(), list.end(), [](auto &a, auto &b) {
        return a.begin > b.begin;
    });
    for (auto &edit : list) {
        if (edit.begin <= edit.end && edit.end <= text.size()) {
            text.replace(edit.begin, edit.end - edit.begin, edit.newText);
        }
    }
    return text;
}

/// A snippet's text without its fields' markers ($1, ${2:name}, $0)
std::string withoutSnippetFields(std::string_view snippet) {
    auto ret = std::string{};
    for (size_t i = 0; i < snippet.size(); ++i) {
        const auto c = snippet[i];
        if (c == '\\' && i + 1 < snippet.size()) {
            ret.push_back(snippet[++i]);
            continue;
        }
        if (c != '$' || i + 1 >= snippet.size()) {
            ret.push_back(c);
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(snippet[i + 1]))) {
            while (i + 1 < snippet.size() &&
                   std::isdigit(static_cast<unsigned char>(snippet[i + 1]))) {
                ++i;
            }
            continue;
        }
        if (snippet[i + 1] == '{') {
            // ${1:text} is text, ${1} nothing
            auto colon = snippet.find(':', i);
            auto end = snippet.find('}', i);
            if (end == std::string_view::npos) {
                ret.push_back(c);
                continue;
            }
            if (colon != std::string_view::npos && colon < end) {
                ret += snippet.substr(colon + 1, end - colon - 1);
            }
            i = end;
            continue;
        }
        ret.push_back(c);
    }
    return ret;
}

std::string completionKind(long kind) {
    // CompletionItemKind (LSP): 2 method, 3 function, 4 constructor, 5
    // field, 6 variable, 7 class, 8 interface, 9 module, 10 property, 12
    // value, 13 enum, 14 keyword, 15 snippet, 17 file, 19 folder, 20 enum
    // member, 21 constant, 22 struct, 24 operator, 25 type parameter
    switch (kind) {
    case 2:
    case 3:
    case 4:
        return "fn";
    case 5:
    case 6:
    case 10:
        return "var";
    case 7:
    case 8:
    case 22:
        return "cls";
    case 9:
        return "mod";
    case 12:
    case 20:
    case 21:
        return "con";
    case 13:
        return "enm";
    case 14:
        return "kw";
    case 15:
        return "snp";
    case 17:
        return "fil";
    case 19:
        return "dir";
    case 24:
        return "op";
    case 25:
        return "typ";
    default:
        return {};
    }
}

std::optional<ICompletionSource::TextEdit::Range> lspRange(
    const nlohmann::json &range) {
    if (!range.is_object()) {
        return std::nullopt;
    }
    auto start = range.find("start");
    auto end = range.find("end");
    if (start == range.end() || end == range.end()) {
        return std::nullopt;
    }
    auto position = [](const nlohmann::json &at) {
        return Position(std::max(numberMember(at, "character", 0), 0L),
                        std::max(numberMember(at, "line", 0), 0L));
    };
    return ICompletionSource::TextEdit::Range{position(*start), position(*end)};
}

ICompletionSource::CompletionItem completionItem(const nlohmann::json &item) {
    auto ret = ICompletionSource::CompletionItem{};
    auto label = stringMember(item, "label");
    // clangd begins labels with a space, or a bullet when choosing it also
    // adds an #include
    if (label.starts_with(" ")) {
        label.erase(0, 1);
    }
    else if (label.starts_with("•")) {
        label.erase(0, std::string_view{"•"}.size());
    }
    ret.name = label;
    ret.filterText = stringMember(item, "filterText");
    if (ret.filterText.empty()) {
        ret.filterText = label;
    }
    ret.lowerCaseText = toLower(ret.filterText);
    ret.kind = completionKind(numberMember(item, "kind", 0));

    const auto snippet = numberMember(item, "insertTextFormat", 1) == 2;
    auto text = std::string{};
    if (auto edit = item.find("textEdit");
        edit != item.end() && edit->is_object()) {
        text = stringMember(*edit, "newText");
        // A TextEdit's range, or an InsertReplaceEdit's insert range
        ret.edit.range =
            edit->contains("range")
                ? lspRange((*edit)["range"])
                : lspRange(edit->value("insert", nlohmann::json{}));
    }
    else {
        text = stringMember(item, "insertText");
    }
    if (text.empty()) {
        text = label;
    }
    ret.edit.text = snippet ? withoutSnippetFields(text) : text;

    auto description = stringMember(item, "detail");
    if (auto edits = item.find("additionalTextEdits");
        edits != item.end() && edits->is_array()) {
        for (auto &edit : *edits) {
            if (!edit.is_object()) {
                continue;
            }
            auto range = lspRange(edit.value("range", nlohmann::json{}));
            if (!range) {
                continue;
            }
            auto newText = stringMember(edit, "newText");
            // An #include it adds: said after the detail
            if (newText.starts_with("#include ")) {
                auto header = newText.substr(9);
                while (!header.empty() &&
                       (header.back() == '\n' || header.back() == '\r')) {
                    header.pop_back();
                }
                description += (description.empty() ? "+" : "  +") + header;
            }
            ret.additionalEdits.push_back({.range = range, .text = newText});
        }
    }
    ret.description = FString{description};
    return ret;
}

std::vector<CodeAction> codeActions(const nlohmann::json &result) {
    auto ret = std::vector<CodeAction>{};
    if (!result.is_array()) {
        return ret;
    }
    for (auto &item : result) {
        if (!item.is_object()) {
            continue;
        }
        auto action = CodeAction{};
        action.title = stringMember(item, "title");
        if (auto command = item.find("command");
            command != item.end() && command->is_string()) {
            action.command = item; // A bare Command
        }
        else {
            action.kind = stringMember(item, "kind");
            if (auto preferred = item.find("isPreferred");
                preferred != item.end() && preferred->is_boolean()) {
                action.preferred = preferred->get<bool>();
            }
            if (auto edit = item.find("edit");
                edit != item.end() && edit->is_object()) {
                action.edit = *edit;
            }
            if (auto command = item.find("command");
                command != item.end() && command->is_object()) {
                action.command = *command;
            }
        }
        if (action.title.empty() ||
            (action.edit.is_null() && action.command.is_null())) {
            continue;
        }
        ret.push_back(std::move(action));
    }
    auto rank = [](const CodeAction &action) {
        return action.preferred                      ? 0
               : action.kind.starts_with("quickfix") ? 1
                                                     : 2;
    };
    std::stable_sort(ret.begin(), ret.end(), [&](auto &a, auto &b) {
        return rank(a) < rank(b);
    });
    return ret;
}

Changes workspaceChanges(
    const nlohmann::json &edit,
    const std::function<std::filesystem::path(const std::string &)> &file) {
    auto ret = Changes{};
    if (!edit.is_object()) {
        return ret;
    }
    auto add = [&](const std::string &uri, const nlohmann::json &edits) {
        if (!edits.is_array()) {
            return;
        }
        auto &changes = ret[file(uri)];
        for (auto &textEdit : edits) {
            if (!textEdit.is_object() || !textEdit.contains("range")) {
                continue;
            }
            auto range = lspRange(textEdit["range"]);
            if (!range) {
                continue;
            }
            changes.changes.push_back({
                .begin = range->begin,
                .end = range->end,
                .newText = stringMember(textEdit, "newText"),
            });
        }
    };
    if (auto changes = edit.find("changes");
        changes != edit.end() && changes->is_object()) {
        for (auto &[uri, edits] : changes->items()) {
            add(uri, edits);
        }
    }
    if (auto documentChanges = edit.find("documentChanges");
        documentChanges != edit.end() && documentChanges->is_array()) {
        for (auto &change : *documentChanges) {
            // A TextDocumentEdit; CreateFile, RenameFile and DeleteFile
            // have a "kind" instead
            if (!change.is_object() || change.contains("kind")) {
                continue;
            }
            auto document = change.find("textDocument");
            if (document == change.end() || !document->is_object()) {
                continue;
            }
            add(stringMember(*document, "uri"),
                change.value("edits", nlohmann::json::array()));
        }
    }
    return ret;
}

nlohmann::json lspDiagnostic(const Diagnostics::Diagnostic &diagnostic) {
    auto position = [](Position at) {
        return nlohmann::json{{"line", at.y()}, {"character", at.x()}};
    };
    const auto severity = diagnostic.type == DiagnosticType::Error     ? 1
                          : diagnostic.type == DiagnosticType::Warning ? 2
                                                                       : 3;
    return {
        {"range",
         {{"start", position(diagnostic.range.begin)},
          {"end", position(diagnostic.range.end)}}},
        {"severity", severity},
        {"message", diagnostic.message},
    };
}

} // namespace lsptext
