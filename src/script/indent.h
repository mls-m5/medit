#pragma once

#include "meditfwd.h"
#include <filesystem>
#include <memory>
#include <string>

/// Indent lines by amount specified in project settings
void indent(std::shared_ptr<IEnvironment> env);

/// Same as indent but the opposit
void deindent(std::shared_ptr<IEnvironment> env);

/// Files where indentation must be tabs: Makefiles (Makefile, makefile,
/// GNUmakefile, *.mk).
bool wantsTabs(const std::filesystem::path &path);

/// Most of the indented lines (of the first thousand) start with a tab.
bool isIndentedWithTabs(const Buffer &buffer);

/// Indentation with tabs in `editor`'s file: where it must be (wantsTabs)
/// or the file is indented so (isIndentedWithTabs); else spaces.
bool usesTabs(Editor &editor);

/// One step of indentation for `editor`'s file: a tab (usesTabs) or
/// tab_width spaces.
std::string indentUnit(Editor &editor);

/// Tab typed in insert mode: a tab (usesTabs), or spaces to the next
/// tab_width stop.
void insertTab(Editor &editor);

/// The "auto_close_brace" setting (on by default): see newLine.
bool autoCloseBrace();
void autoCloseBrace(bool value);

/// More { than } in `buffer` (around `line`, at most a few thousand lines
/// each way; braces in strings and // comments do not count).
bool lacksClosingBrace(const Buffer &buffer, size_t line);

/// Enter in insert mode: a new line with the line's indentation. After a {
/// one step more (indentUnit), and when the file lacks its } (autoCloseBrace)
/// a } on a line of its own below; a } right after the cursor moves there.
void newLine(Editor &editor);
