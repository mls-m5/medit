#include "text/annotations.h"
#include "syntax/palette.h"
#include <map>

namespace {

std::map<std::string, AnnotationKind, std::less<>> &registeredKinds() {
    static auto kinds = std::map<std::string, AnnotationKind, std::less<>>{};
    return kinds;
}

const AnnotationKind &builtInKind(DiagnosticType type) {
    static const auto note =
        AnnotationKind{"·", ".", Palette::signNote, 0, 0, 10, true, false};
    static const auto warning =
        AnnotationKind{"▲", "W", Palette::signWarning, 0, 0, 20, true, false};
    static const auto error =
        AnnotationKind{"✖", "E", Palette::signError, 0, 0, 30, true, true};
    static const auto breakpoint = AnnotationKind{
        "●", "B", Palette::signBreakpoint, 0, 0, 40, false, true};
    static const auto running = AnnotationKind{"▶",
                                               ">",
                                               Palette::signRunning,
                                               Palette::runningLine,
                                               0,
                                               50,
                                               false,
                                               true};
    switch (type) {
    case DiagnosticType::Note:
        return note;
    case DiagnosticType::Warning:
        return warning;
    case DiagnosticType::Error:
        return error;
    case DiagnosticType::Breakpoint:
        return breakpoint;
    case DiagnosticType::RunningPosition:
        return running;
    }
    return note;
}

} // namespace

const AnnotationKind &annotationKind(
    const Diagnostics::Diagnostic &diagnostic) {
    auto &kinds = registeredKinds();
    if (!kinds.empty()) {
        if (auto it = kinds.find(diagnostic.source); it != kinds.end()) {
            return it->second;
        }
    }
    return builtInKind(diagnostic.type);
}

void registerAnnotationKind(std::string source, AnnotationKind kind) {
    registeredKinds()[std::move(source)] = std::move(kind);
}

const Diagnostics::Diagnostic *topAnnotation(const Diagnostics &diagnostics,
                                             size_t line) {
    const Diagnostics::Diagnostic *ret = nullptr;
    for (auto &diagnostic : diagnostics.list()) {
        if (static_cast<size_t>(diagnostic.range.begin.y()) != line) {
            continue;
        }
        if (!ret || annotationKind(diagnostic).priority >
                        annotationKind(*ret).priority) {
            ret = &diagnostic;
        }
    }
    return ret;
}
