#pragma once

#include "core/archive.h"
#include "core/version.h"
#include <exception>
#include <optional>
#include <string>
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
