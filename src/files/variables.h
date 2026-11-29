#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

/// medit's variables for commands and paths, such as ${BUILD_DIR} (see
/// docs/build-configurations-design.md).
///
/// Only the braced form `${NAME}` is expanded, and only for names set here:
/// `$HOME`, `$1` and `${HOME}` are left for the shell. `$${` gives `${`.
/// Values are inserted as they are, unquoted; values may contain variables
/// themselves.
class Variables {
public:
    /// At most this many rounds of nested variables.
    static constexpr size_t maxDepth = 8;

    void set(std::string name, std::string value) {
        _values[std::move(name)] = std::move(value);
    }

    bool contains(const std::string &name) const {
        return _values.count(name) > 0;
    }

    /// The value as set, not expanded; empty if not set.
    std::string raw(const std::string &name) const;

    /// The value of `name` expanded, or empty with `error` set.
    std::string value(const std::string &name, std::string &error) const;

    /// `text` with every known ${NAME} replaced. On a cycle or too deep
    /// nesting, `error` says which name and the result is empty.
    std::string expand(std::string_view text, std::string &error) const;

    /// `text` expanded as a path; a relative path is relative to `base`.
    std::filesystem::path expandPath(std::string_view text,
                                     const std::filesystem::path &base,
                                     std::string &error) const;

    /// The names in `text` written as ${NAME} that are not set here.
    std::vector<std::string> unknownNames(std::string_view text) const;

    const std::map<std::string, std::string> &values() const {
        return _values;
    }

private:
    std::string expand(std::string_view text,
                       std::string &error,
                       std::vector<std::string> &stack) const;

    std::map<std::string, std::string> _values;
};
