#include "files/variables.h"
#include <algorithm>

namespace {

/// Calls `name(NAME, whole)` for each ${NAME} in `text`, where `whole`
/// is the reference as written, and `literal(text)` for the text between.
/// `$${` counts as the literal text `${`.
template <typename Name, typename Literal>
void scanVariables(std::string_view text, Name name, Literal literal) {
    size_t start = 0;
    size_t i = 0;
    while (i < text.size()) {
        if (text.compare(i, 3, "$${") == 0) {
            literal(text.substr(start, i - start));
            literal("${");
            i += 3;
            start = i;
            continue;
        }
        if (text.compare(i, 2, "${") == 0) {
            auto close = text.find('}', i + 2);
            if (close == std::string_view::npos) {
                break;
            }
            literal(text.substr(start, i - start));
            name(text.substr(i + 2, close - i - 2),
                 text.substr(i, close + 1 - i));
            i = close + 1;
            start = i;
            continue;
        }
        ++i;
    }
    literal(text.substr(start));
}

} // namespace

std::string Variables::raw(const std::string &name) const {
    if (auto it = _values.find(name); it != _values.end()) {
        return it->second;
    }
    return {};
}

std::string Variables::value(const std::string &name,
                             std::string &error) const {
    auto stack = std::vector<std::string>{name};
    return expand(raw(name), error, stack);
}

std::string Variables::expand(std::string_view text, std::string &error) const {
    auto stack = std::vector<std::string>{};
    return expand(text, error, stack);
}

std::string Variables::expand(std::string_view text,
                              std::string &error,
                              std::vector<std::string> &stack) const {
    auto ret = std::string{};
    scanVariables(
        text,
        [&](std::string_view nameView, std::string_view whole) {
            if (!error.empty()) {
                return;
            }
            auto name = std::string{nameView};
            auto it = _values.find(name);
            if (it == _values.end()) {
                ret += whole; // For the shell.
                return;
            }
            if (std::find(stack.begin(), stack.end(), name) != stack.end()) {
                error = "${" + name + "} refers to itself";
                return;
            }
            if (stack.size() >= maxDepth) {
                error = "${" + name + "}: variables nested too deep";
                return;
            }
            stack.push_back(name);
            ret += expand(it->second, error, stack);
            stack.pop_back();
        },
        [&](std::string_view literal) { ret += literal; });
    if (!error.empty()) {
        return {};
    }
    return ret;
}

std::filesystem::path Variables::expandPath(std::string_view text,
                                            const std::filesystem::path &base,
                                            std::string &error) const {
    auto path = std::filesystem::path{expand(text, error)};
    if (!error.empty() || path.empty()) {
        return {};
    }
    if (path.is_relative() && !base.empty()) {
        path = base / path;
    }
    return path.lexically_normal();
}

std::vector<std::string> Variables::unknownNames(std::string_view text) const {
    auto ret = std::vector<std::string>{};
    scanVariables(
        text,
        [&](std::string_view name, std::string_view) {
            auto n = std::string{name};
            if (!contains(n) &&
                std::find(ret.begin(), ret.end(), n) == ret.end()) {
                ret.push_back(n);
            }
        },
        [](std::string_view) {});
    return ret;
}
