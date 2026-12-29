#pragma once

// The diagnostics a page gives an embedded editor (docs/embed-design.md
// "Diagnostics and going to a line"): what editor.setDiagnostics([...]) in
// web/embed/medit-embed.js passes, as medit's own Diagnostics. Without
// emscripten, so the conversion is tested natively.

#include "text/diagnostics.h"
#include <string>
#include <vector>

/// One diagnostic as the page gives it: lines and columns from 1, as
/// compilers print them. An end of 0 means "the same line" and "one
/// character".
struct PageDiagnostic {
    long line = 1;
    long column = 1;
    long endLine = 0;
    long endColumn = 0;
    std::string severity = "error"; ///< "error", "warning", "note" or "info"
    std::string message;
};

/// The source the page's diagnostics are published under, so publishing
/// again replaces only them.
inline constexpr auto pageDiagnosticsSource = "page";

inline DiagnosticType pageDiagnosticType(const std::string &severity) {
    if (severity == "warning") {
        return DiagnosticType::Warning;
    }
    if (severity == "note" || severity == "info" || severity == "remark") {
        return DiagnosticType::Note;
    }
    return DiagnosticType::Error;
}

/// From the page's (1-based, inclusive start) to medit's (0-based)
inline Diagnostics::Diagnostic toDiagnostic(const PageDiagnostic &page) {
    auto zeroBased = [](long value) {
        return static_cast<size_t>(value > 1 ? value - 1 : 0);
    };
    const auto line = zeroBased(page.line);
    const auto column = zeroBased(page.column);
    auto endLine = page.endLine > 0 ? zeroBased(page.endLine) : line;
    auto endColumn =
        page.endColumn > 0 ? zeroBased(page.endColumn) : column + 1;
    if (endLine < line || (endLine == line && endColumn <= column)) {
        endLine = line;
        endColumn = column + 1;
    }
    return {
        .type = pageDiagnosticType(page.severity),
        .source = pageDiagnosticsSource,
        .message = page.message,
        .range = {{column, line}, {endColumn, endLine}},
    };
}

inline std::vector<Diagnostics::Diagnostic> toDiagnostics(
    const std::vector<PageDiagnostic> &page) {
    auto ret = std::vector<Diagnostics::Diagnostic>{};
    ret.reserve(page.size());
    for (auto &item : page) {
        ret.push_back(toDiagnostic(item));
    }
    return ret;
}
