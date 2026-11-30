#pragma once

#include "core/archive.h"
#include "core/version.h"
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The first message both ways (docs/version-design.md):
///   {"method": "hello", "version": [0, 1, 0], "build": "a1b2c3d-dirty"}
/// Only the numbers decide whether the two can talk (Version::compatible).

inline void writeHello(Archive &arch, const Version &version) {
    arch.set("method", std::string{"hello"});
    arch.set(
        "version",
        std::vector<long long>{version.major, version.minor, version.step});
    arch.set("build", version.build);
}

/// Text from the other side to show as it is: whole UTF-8 characters only,
/// no control characters, at most `maxCharacters` of them
inline std::string plainText(std::string_view text, size_t maxCharacters) {
    auto result = std::string{};
    size_t characters = 0;
    for (size_t i = 0; i < text.size() && characters < maxCharacters;) {
        const auto c = static_cast<unsigned char>(text[i]);
        size_t size = c < 0x80    ? 1
                      : c >= 0xf0 ? 4
                      : c >= 0xe0 ? 3
                      : c >= 0xc0 ? 2
                                  : 0;
        if (size == 0 || i + size > text.size()) {
            ++i; // Not the start of a character
            continue;
        }
        auto whole = true;
        for (size_t k = 1; k < size; ++k) {
            whole = whole &&
                    (static_cast<unsigned char>(text[i + k]) & 0xc0) == 0x80;
        }
        if (whole && !(size == 1 && (c < 0x20 || c == 0x7f))) {
            result.append(text.substr(i, size));
            ++characters;
        }
        i += whole ? size : 1;
    }
    return result;
}

/// The version in a hello, or none when it has none that can be read
inline std::optional<Version> readHello(Archive &arch) {
    auto numbers = std::vector<long long>{};
    try {
        arch("version", numbers); // Throws when there is no list
    }
    catch (const std::exception &) {
        return std::nullopt;
    }
    if (numbers.size() != 3) {
        return std::nullopt;
    }
    auto version = Version{static_cast<int>(numbers.at(0)),
                           static_cast<int>(numbers.at(1)),
                           static_cast<int>(numbers.at(2)),
                           "unknown"};
    arch("build", version.build);
    return version;
}
