#pragma once

#include "text/diagnostics.h"
#include "text/formattype.h"
#include <string>
#include <string_view>

/// How an annotation (a Diagnostic) is shown: its sign in the column left
/// of the line numbers, the line's color, its message. The built-in kinds
/// follow DiagnosticType; a plugin registers its own for the diagnostics of
/// its source (Diagnostic::source), such as "search" or "git".
struct AnnotationKind {
    std::string sign;      ///< One column wide
    std::string asciiSign; ///< With "signs": "ascii"
    FormatType signFormat = 0;
    /// Drawn over the whole line, 0 for none (the debugger's position).
    FormatType lineFormat = 0;
    /// Drawn over the annotation's range, 0 for none (search matches).
    FormatType rangeFormat = 0;
    /// The highest is shown when a line has several.
    int priority = 0;
    /// Its message after the end of the line (errors, warnings, notes).
    bool messageAtEnd = false;
    /// Marked in the scrollbar.
    bool inScrollbar = false;
};

/// The kind of `diagnostic`: the one registered for its source, else that of
/// its type.
const AnnotationKind &annotationKind(const Diagnostics::Diagnostic &diagnostic);

/// Adds or replaces the kind of the diagnostics from `source`.
void registerAnnotationKind(std::string source, AnnotationKind kind);

/// The annotation shown on `line`: the one of the highest priority, or null.
const Diagnostics::Diagnostic *topAnnotation(const Diagnostics &diagnostics,
                                             size_t line);
