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
