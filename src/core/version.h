#pragma once

#include <string>

/// medit's version: major.minor.step+build, as "0.1.0+a1b2c3d-dirty" (see
/// docs/version-design.md). A different major or minor can't talk over the
/// network (a breaking change); a different step can.
struct Version {
    int major = 0;
    int minor = 0;
    int step = 0;
    /// The commit, "-dirty" after it with uncommitted changes; "unknown"
    /// without git. Shown, never compared.
    std::string build;

    std::string text() const {
        return std::to_string(major) + "." + std::to_string(minor) + "." +
               std::to_string(step) + "+" + build;
    }

    /// Whether builds of these versions can talk to each other
    bool compatible(const Version &other) const {
        return major == other.major && minor == other.minor;
    }
};

/// This build's version, generated at build time
const Version &meditVersion();
