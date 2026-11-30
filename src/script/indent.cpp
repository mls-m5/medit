#include "indent.h"
#include "files/project.h"
#include "script/ienvironment.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "text/displaycolumns.h"
#include "views/editor.h"

void indent(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();

    const auto selection = editor.selection();
    const auto selectionStart = selection.begin().y();
    const auto selectionEnd = selection.end().y();

    const auto indent = FString{env->project().indentWidth(), ' '};

    for (size_t i = selectionStart; i <= selectionEnd; ++i) {
        insert(Cursor{editor.buffer(), 0, i}, indent);
    }

    editor.buffer().history().markMajor();
}

void deindent(std::shared_ptr<IEnvironment> env) {
    auto &editor = env->editor();

    const auto selection = editor.selection();
    const auto selectionStart = selection.begin().y();
    const auto selectionEnd = selection.end().y();

    auto &buffer = editor.buffer();

    const auto indentWidth = env->project().indentWidth();

    const auto space = Utf8Char{' '};

    /// Only remove characters if they are spaces
    for (size_t i = selectionStart; i <= selectionEnd; ++i) {
        auto iw = indentWidth;
        auto line = buffer.lineAt(i);
        // Short and empty lines have less to remove.
        for (size_t j = 0; j < iw; ++j) {
            if (j >= line.size() || line.at(j) != space) {
                iw = j;
                break;
            }
        }
        erase(CursorRange{buffer, {0, i}, {iw, i}});
    }

    editor.buffer().history().markMajor();
}

bool wantsTabs(const std::filesystem::path &path) {
    const auto name = path.filename().string();
    return name == "Makefile" || name == "makefile" || name == "GNUmakefile" ||
           path.extension() == ".mk";
}

bool isIndentedWithTabs(const Buffer &buffer) {
    // The first lines are enough to tell.
    constexpr auto maxLines = size_t{1000};
    auto tabs = size_t{0};
    auto spaces = size_t{0};
    const auto &lines = buffer.lines();
    for (size_t y = 0; y < lines.size() && y < maxLines; ++y) {
        const auto &line = lines.at(y);
        if (line.empty()) {
            continue;
        }
        if (line.front().c == '\t') {
            ++tabs;
        }
        else if (line.front().c == ' ') {
            ++spaces;
        }
    }
    return tabs > spaces;
}

bool usesTabs(Editor &editor) {
    return wantsTabs(editor.path()) || isIndentedWithTabs(editor.buffer());
}

std::string indentUnit(Editor &editor) {
    if (usesTabs(editor)) {
        return "\t";
    }
    const auto width = editor.bufferView().tabWidth();
    return std::string(width ? width : 4, ' ');
}

void insertTab(Editor &editor) {
    auto cursor = editor.cursor();
    if (usesTabs(editor)) {
        editor.cursor(insert('\t', cursor));
        return;
    }
    // Spaces to the next tab stop, as a tab would be drawn.
    const auto width = std::max<size_t>(editor.bufferView().tabWidth(), 1);
    const auto column =
        columnOf(cursor.buffer().lineAt(cursor.y()), cursor.x(), width);
    const auto count = width - column % width;
    editor.cursor(insert(cursor, FString{count, ' '}));
}

namespace {

bool autoCloseBraceValue = true;

/// The line's text as characters, blanks at its start counted.
std::string lineText(const Buffer &buffer, size_t y) {
    return std::string{buffer.lineAt(y)};
}

} // namespace

bool autoCloseBrace() {
    return autoCloseBraceValue;
}

void autoCloseBrace(bool value) {
    autoCloseBraceValue = value;
}

bool lacksClosingBrace(const Buffer &buffer, size_t line) {
    constexpr auto reach = size_t{5000};
    const auto count = buffer.lines().size();
    const auto first = line > reach ? line - reach : 0;
    const auto last = std::min(count, line + reach);
    auto depth = long{0};
    for (auto y = first; y < last; ++y) {
        const auto text = lineText(buffer, y);
        auto quote = char{0};
        for (size_t i = 0; i < text.size(); ++i) {
            const auto c = text[i];
            if (quote) {
                if (c == '\\') {
                    ++i; // An escaped character
                }
                else if (c == quote) {
                    quote = 0;
                }
                continue;
            }
            if (c == '"' || c == '\'') {
                quote = c;
            }
            else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                break; // The rest is a comment.
            }
            else if (c == '{') {
                ++depth;
            }
            else if (c == '}') {
                --depth;
            }
        }
    }
    return depth > 0;
}

void newLine(Editor &editor) {
    auto cursor = editor.cursor();
    auto &buffer = cursor.buffer();
    const auto y = cursor.y();
    const auto line = FString{buffer.lineAt(y)};
    auto base = indentation(cursor);

    // Right after a { (blanks between allowed)?
    auto before = cursor.x();
    while (before > 0 &&
           (line.at(before - 1).c == ' ' || line.at(before - 1).c == '\t')) {
        --before;
    }
    const auto afterBrace = before > 0 && line.at(before - 1).c == '{';
    // A } right after the cursor ("{|}")?
    auto after = cursor.x();
    while (after < line.size() &&
           (line.at(after).c == ' ' || line.at(after).c == '\t')) {
        ++after;
    }
    const auto closesHere = after < line.size() && line.at(after).c == '}';

    auto lineStart = split(cursor); // The rest of the line below
    if (!afterBrace) {
        editor.cursor(insert(lineStart, base));
        return;
    }
    auto inner = base;
    inner += FString{indentUnit(editor)};
    if (closesHere) {
        // {|} : the } on its own line under the {.
        auto text = inner;
        text += FString{"\n"};
        text += base;
        insert(lineStart, text);
        editor.cursor(Cursor{buffer, inner.size(), y + 1});
        return;
    }
    auto at = insert(lineStart, inner);
    if (autoCloseBrace() && lacksClosingBrace(buffer, y)) {
        // The } it lacks, below the new line.
        insert(::end(Cursor{buffer, 0, y + 1}),
               FString{"\n"} + base + FString{"}"});
    }
    editor.cursor(Cursor{buffer, at.x(), y + 1});
}
