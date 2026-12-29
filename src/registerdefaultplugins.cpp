#include "registerdefaultplugins.h"
#include "core/coreenvironment.h"
#include "core/plugins.h"
#include "navigation/headernavigation.h"
#include "plugin/genericformat.h"
#include "plugin/git.h"
#include "plugin/jsonformat.h"
#include "plugin/markdowntools.h"
#include "plugin/wordstatistics.h"
#include "script/gitlog.h"
#include "script/standardcommands.h"
#include "syntax/basichighligting.h"
#include "syntax/markdownhighlighting.h"
#include "syntax/markdownnavigation.h"
#include "syntax/matsprakhighlighting.h"

#include "plugin/lsp/lspplugin.h"

#ifndef __EMSCRIPTEN__
#include "plugin/gdbdebugger.h"
#endif

#ifdef ENABLE_LEGACY_CLANG_PLUGIN
#include "clang/clangannotation.h"
#include "clang/clangcompletion.h"
#include "clang/clangnavigation.h"
#endif

void registerDefaultPlugins(CoreEnvironment &core) {
    auto &container = core.plugins();
    container.createPlugin<GenericFormat>(core.commandRunner());
    container.createPlugin<BasicHighlighting>();
    container.createPlugin<MarkdownHighlighting>();
    container.createPlugin<MatsprakHighlighting>();
    container.createPlugin<JsonFormat>();
    container.createPlugin<HeaderNavigation>();
    container.createPlugin<MarkdownNavigation>();
    container.createPlugin<GitLogNavigation>();

    // In the browser for the page's servers only (LspConfiguration::addServer)
    LspPlugin::registerPlugin(core, container);
#ifndef __EMSCRIPTEN__
    container.createPlugin<GdbDebugger>();
#endif

    // TODO: Move standardcommands to live in core environment
    registerGitCommands(StandardCommands::get());
    registerWordStatistics(StandardCommands::get());
    registerMarkdownTools(StandardCommands::get());
}
