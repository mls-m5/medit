#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// What medit reads from a CMake project: its presets, and the targets and
/// tests of a build directory (see docs/cmake-integration-design.md).

/// A configure preset from CMakePresets.json or CMakeUserPresets.json.
struct CMakePreset {
    std::string name;
    std::filesystem::path binaryDir; ///< Absolute; empty if not set
    std::string buildType;           ///< CMAKE_BUILD_TYPE; empty if not set

    bool operator==(const CMakePreset &) const = default;
};

/// The visible configure presets of the project in `sourceDir`, with
/// `inherits` and the macros ${sourceDir}, ${sourceParentDir},
/// ${sourceDirName} and ${presetName} resolved. `error` says why a file
/// could not be read.
std::vector<CMakePreset> readCMakePresets(
    const std::filesystem::path &sourceDir, std::string &error);

/// Something to run: an executable target, a ctest test, or a suite or a
/// case in a test program (see parseMlsUnitTestList).
struct RunTarget {
    enum Kind {
        Executable,
        Test,
        TestSuite,
        TestCase,
    };
    Kind kind = Executable;
    /// Unique among the targets: "medit", "medit_tests",
    /// "medit_tests/Variables", "medit_tests/Variables/a case".
    std::string id;
    std::string name;                       ///< As shown: "Variables"
    std::string test;                       ///< The ctest name, for tests
    std::vector<std::string> command;       ///< The program and its arguments
    std::filesystem::path workingDirectory; ///< Empty: ${WORKING_DIR}
    std::vector<std::filesystem::path> sources; ///< Absolute, if known

    bool operator==(const RunTarget &) const = default;
};

/// Writes the File API query for the code model in `buildDir`, so that the
/// next configure writes the targets. Does nothing if it is there.
/// @return An error message, or empty.
std::string writeCMakeQuery(const std::filesystem::path &buildDir);

/// The executable targets of the newest File API reply in `buildDir`, for
/// the build type `buildType` (multi-config generators have several).
/// Nothing, with `error` saying so, if there is no reply.
std::vector<RunTarget> readCMakeTargets(const std::filesystem::path &buildDir,
                                        const std::string &buildType,
                                        std::string &error);

/// The tests in the output of `ctest --show-only=json-v1`.
std::vector<RunTarget> parseCTestJson(std::string_view json,
                                      std::string &error);

/// The suites and cases of an mls-unit-test program from the output of
/// `program -l`, below `test`: a suite runs as `program SUITE`, a case as
/// `program SUITE --case NAME`. Nothing if it is not that output.
std::vector<RunTarget> parseMlsUnitTestList(std::string_view output,
                                            const RunTarget &test);

/// `command` as one shell command line, each argument quoted if needed.
std::string shellCommandLine(const std::vector<std::string> &command);
