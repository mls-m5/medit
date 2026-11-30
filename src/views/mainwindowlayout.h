#pragma once

#include <algorithm>
#include <cstddef>

// Character-cell geometry shared by the GUI and terminal window.
struct MainWindowLayout {
    size_t sidebarWidth = 0; // Includes the separator.
    size_t editorWidth = 0;
    size_t editorHeight = 0;
    size_t consoleRows = 0; // Includes the separator, excludes the status bar.

    /// The tree is never narrower than this; it is hidden instead.
    static constexpr size_t minimumSidebarWidth = 15;
    static constexpr size_t defaultSidebarWidth = 25;
    static constexpr size_t minimumEditorWidth = 8;

    /// `split` is the console's preferred rows (with its separator) and
    /// `sidebarWidth` the tree's preferred width (with its divider). Both
    /// shrink to leave room for the editors.
    static MainWindowLayout calculate(size_t width,
                                      size_t height,
                                      size_t editorCount,
                                      bool sidebarRequested,
                                      bool showConsole,
                                      size_t split,
                                      size_t sidebarWidth = defaultSidebarWidth,
                                      bool statusLine = true) {
        MainWindowLayout result;
        const auto statusRows = statusLine ? size_t{1} : size_t{0};
        const auto contentHeight =
            height > statusRows ? height - statusRows : 0;
        // Leave at least one editor row when the console is visible.
        if (showConsole && contentHeight > 1 && split > 1) {
            result.consoleRows = std::min(split - 1, contentHeight - 1);
        }
        result.editorHeight = contentHeight - result.consoleRows;
        const auto editorsNeed = editorCount * minimumEditorWidth;
        if (sidebarRequested && result.editorHeight > 0 && editorCount > 0 &&
            width >= editorsNeed + minimumSidebarWidth) {
            result.sidebarWidth = std::clamp(
                sidebarWidth, minimumSidebarWidth, width - editorsNeed);
        }
        result.editorWidth = width - result.sidebarWidth;
        return result;
    }

    size_t editorX(size_t index, size_t count) const {
        return sidebarWidth + index * (editorWidth / count) +
               std::min(index, editorWidth % count);
    }

    size_t editorColumns(size_t index, size_t count) const {
        return editorWidth / count + (index < editorWidth % count ? 1 : 0);
    }
};
