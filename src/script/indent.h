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

/// One step of indentation for `editor`'s file: a tab where it must be
/// (wantsTabs), else tab_width spaces.
std::string indentUnit(Editor &editor);
