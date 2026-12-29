#include "lsptext.h"
#include "syntax/palette.h"
#include "text/displaycolumns.h"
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

} // namespace lsptext
