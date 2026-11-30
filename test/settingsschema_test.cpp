#include "files/config.h"
#include "files/projectsettings.h"
#include "files/settingsschema.h"
#include "mls-unit-test/unittest.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <json/json.h>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

namespace settings_schema_test {

const SettingInfo &setting(const std::string &key) {
    for (auto &s : settingsSchema()) {
        if (s.key == key) {
            return s;
        }
    }
    throw std::runtime_error{"no setting " + key};
}

struct TemporaryFile {
    std::filesystem::path directory;
    std::filesystem::path path;

    explicit TemporaryFile(const std::string &content) {
        auto pattern = (std::filesystem::temp_directory_path() /
                        "medit-settings-test-XXXXXX")
                           .string();
        if (!mkdtemp(pattern.data())) {
            throw std::runtime_error{"cannot create a directory"};
        }
        directory = pattern;
        path = directory / ".medit.json";
        std::ofstream{path} << content;
    }

    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    std::string read() const {
        auto file = std::ifstream{path};
        auto ss = std::ostringstream{};
        ss << file.rdbuf();
        return ss.str();
    }

    Json json() const {
        return Json::Parse(read());
    }
};

/// HOME set to a new directory, so that no real global settings are read.
struct TemporaryHome {
    std::optional<std::string> previous;
    TemporaryFile directory{""};

    TemporaryHome() {
        if (auto home = std::getenv("HOME")) {
            previous = home;
        }
        setenv("HOME", directory.directory.c_str(), 1);
    }

    ~TemporaryHome() {
        if (previous) {
            setenv("HOME", previous->c_str(), 1);
        }
        else {
            unsetenv("HOME");
        }
    }

    void writeGlobal(const std::string &content) {
        auto path = globalSettingsPath();
        std::filesystem::create_directories(path.parent_path());
        std::ofstream{path} << content;
    }
};

} // namespace settings_schema_test

TEST_SUIT_BEGIN(SettingsSchema)

TEST_CASE("values are read from the file, also nested ones") {
    using namespace settings_schema_test;
    const auto json = Json::Parse(
        R"({"tab_width": 8, "build": "make", "debug": {"command": "medit"}})");
    EXPECT_EQ(settingValue(json, setting("tab_width")).value(), "8");
    EXPECT_EQ(settingValue(json, setting("build")).value(), "make");
    EXPECT_EQ(settingValue(json, setting("debug.command")).value(), "medit");
    EXPECT_FALSE(settingValue(json, setting("run")).has_value());
    EXPECT_FALSE(settingValue(json, setting("debug.working_dir")).has_value());
}

TEST_CASE("setting a value keeps the other keys and writes numbers") {
    using namespace settings_schema_test;
    auto json = Json::Parse(R"({"build": "make", "debug2": {"command": "x"}})");
    setSettingValue(json, setting("tab_width"), "8");
    setSettingValue(json, setting("debug.command"), "medit");
    setSettingValue(json, setting("build"), "make -j8");

    EXPECT_EQ(json.find("tab_width")->type, Json::Number);
    EXPECT_EQ(json["tab_width"].value, "8");
    EXPECT_EQ(json["build"].string(), "make -j8");
    EXPECT_EQ(json["debug"]["command"].string(), "medit");
    EXPECT_EQ(json["debug2"]["command"].string(), "x");
    // In the order they were, new keys after.
    EXPECT_EQ(json.at(0).name, "build");
    EXPECT_EQ(json.at(1).name, "debug2");
    EXPECT_EQ(json.at(2).name, "tab_width");

    setSettingValue(json, setting("build"), std::nullopt);
    setSettingValue(json, setting("run"), std::nullopt); // Was not set.
    EXPECT_TRUE(json.find("build") == json.end());
    EXPECT_EQ(json.size(), 3u);
}

TEST_CASE("writing a setting keeps the rest of the file") {
    using namespace settings_schema_test;
    auto file = TemporaryFile{R"({
    "build": "make",
    "debug2": {"working_dir": "test", "command": "tests"}
})"};
    EXPECT_EQ(writeSetting(file.path.string(), setting("tab_width"), "2"), "");
    auto json = file.json();
    EXPECT_EQ(json["tab_width"].value, "2");
    EXPECT_EQ(json["build"].string(), "make");
    EXPECT_EQ(json["debug2"]["command"].string(), "tests");

    EXPECT_EQ(writeSetting(file.path.string(), setting("build"), std::nullopt),
              "");
    const auto written = file.json();
    EXPECT_TRUE(written.find("build") == written.end());
    EXPECT_FALSE(std::filesystem::exists(file.path.string() + ".tmp"));
}

TEST_CASE("a file that cannot be read is not written") {
    using namespace settings_schema_test;
    auto file = TemporaryFile{R"({"build": "make", oops})"};
    const auto before = file.read();
    EXPECT_NE(writeSetting(file.path.string(), setting("tab_width"), "2"), "");
    EXPECT_EQ(file.read(), before);
}

TEST_CASE("a missing file is created") {
    using namespace settings_schema_test;
    auto file = TemporaryFile{""};
    std::filesystem::remove(file.path);
    EXPECT_EQ(writeSetting(file.path.string(), setting("run"), "./a.out"), "");
    EXPECT_EQ(file.json()["run"].string(), "./a.out");
}

TEST_CASE("loading resets settings removed from the file") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    auto file = TemporaryFile{
        R"({"build": "make", "run": "./a", "tab_width": 8,
            "debug": {"command": "a", "working_dir": "out"}})"};
    auto settings = ProjectSettings{};
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.buildCommand, "make");
    EXPECT_EQ(settings.runCommand, "./a");
    EXPECT_EQ(settings.tabWidth, 8u);
    EXPECT_EQ(settings.debug.command, "a");
    EXPECT_EQ(settings.debug.workingDir, "out");

    std::ofstream{file.path} << R"({"tab_width": 99})";
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.buildCommand, "");
    EXPECT_EQ(settings.runCommand, "");
    EXPECT_EQ(settings.tabWidth, 0u); // Out of range: the default.
    EXPECT_EQ(settings.debug.command, "");
}

TEST_CASE("global settings apply where the project does not set them") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    home.writeGlobal(R"({"tab_width": 6, "vertical_movement": "character",
                         "build": "not for every project"})");
    auto file = TemporaryFile{R"({"tab_width": 3})"};
    auto settings = ProjectSettings{};
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.tabWidth, 3u);                  // The project's own.
    EXPECT_EQ(settings.verticalMovement, "character"); // The global one.
    EXPECT_EQ(settings.buildCommand, "");              // Not a global setting.

    std::ofstream{file.path} << "{}";
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.tabWidth, 6u);
}

TEST_CASE("global settings apply without a project file") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    home.writeGlobal(R"({"web_root": "/srv/client", "tab_width": 6})");
    auto settings = ProjectSettings{};
    EXPECT_EQ(settings.load(home.directory.directory / "no-project.json"),
              false);
    EXPECT_EQ(settings.webRoot, "/srv/client");
    EXPECT_EQ(settings.tabWidth, 6u);
}

TEST_CASE("the host's settings are never read from the project's file") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    home.writeGlobal(R"({"share_approval": "anyone"})");
    // What a guest could write in the shared project
    auto file = TemporaryFile{
        R"({"share_outside_project": "on", "share_approval": "none",
            "share_allowed_paths": "/"})"};
    auto settings = ProjectSettings{};
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.shareOutsideProject, "");
    EXPECT_EQ(settings.shareApproval, "anyone"); // The global one
    EXPECT_EQ(settings.shareAllowedPaths, "");
}

TEST_CASE("the debug working directory is from the root, and created") {
    using namespace settings_schema_test;
    auto file = TemporaryFile{""};
    auto settings = ProjectSettings{};
    settings.root = file.directory;
    auto error = std::string{};
    // Not set: ${WORKING_DIR}, the build directory, which does not exist yet.
    EXPECT_EQ(settings.debugWorkingDirectory(settings.vars(), error),
              file.directory);
    EXPECT_EQ(error, "");

    settings.debug.workingDir = "build/default";
    const auto path = settings.debugWorkingDirectory(settings.vars(), error);
    EXPECT_EQ(error, "");
    EXPECT_EQ(path, file.directory / "build" / "default");
    EXPECT_TRUE(std::filesystem::is_directory(path));
    // Again, when it exists.
    EXPECT_EQ(settings.debugWorkingDirectory(settings.vars(), error), path);

    // Now the default, ${WORKING_DIR}, exists.
    settings.debug.workingDir.clear();
    EXPECT_EQ(settings.debugWorkingDirectory(settings.vars(), error), path);

    // With variables.
    settings.debug.workingDir = "${BUILD_DIR}/test";
    EXPECT_EQ(settings.debugWorkingDirectory(settings.vars(), error),
              path / "test");

    // A file in the way.
    std::ofstream{file.directory / "taken"} << "x";
    settings.debug.workingDir = "taken";
    EXPECT_TRUE(settings.debugWorkingDirectory(settings.vars(), error).empty());
    EXPECT_NE(error, "");
}

TEST_CASE("the built-in variables have defaults, and absolute directories") {
    auto settings = ProjectSettings{};
    settings.root = "/p";
    auto vars = settings.vars();
    auto error = std::string{};
    EXPECT_EQ(vars.expand("${PROJECT_DIR}", error), "/p");
    EXPECT_EQ(vars.expand("${SOURCE_DIR}", error), "/p");
    EXPECT_EQ(vars.expand("${CONFIGURATION}", error), "default");
    EXPECT_EQ(vars.expand("${BUILD_DIR}", error), "/p/build/default");
    EXPECT_EQ(vars.expand("${BUILD_TYPE}", error), "Debug");
    EXPECT_EQ(vars.expand("${WORKING_DIR}", error), "/p/build/default");
    EXPECT_EQ(vars.expand("${JOBS}", error),
              std::to_string(ProjectSettings::defaultJobs()));
    settings.buildJobs = 3;
    EXPECT_EQ(settings.vars().expand("${JOBS}", error), "3");

    settings.configuration = "release";
    settings.buildType = "Release";
    settings.buildDir = "out/${CONFIGURATION}"; // Relative to the root
    settings.workingDir = "${BUILD_DIR}/bin";
    vars = settings.vars();
    EXPECT_EQ(vars.expand("${BUILD_DIR}", error), "/p/out/release");
    EXPECT_EQ(vars.expand("${BUILD_TYPE}", error), "Release");
    EXPECT_EQ(vars.expand("${WORKING_DIR}", error), "/p/out/release/bin");
    EXPECT_EQ(error, "");
}

TEST_CASE("the project's own variables are read, not over built-in ones") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    auto file = TemporaryFile{R"({
        "variables": {"DATA": "${SOURCE_DIR}/data", "BUILD_DIR": "/x"},
        "run": "./medit ${DATA}"
    })"};
    auto settings = ProjectSettings{};
    ASSERT_EQ(settings.load(file.path), true);
    auto error = std::string{};
    const auto vars = settings.vars();
    EXPECT_EQ(vars.expand(settings.runCommand, error),
              "./medit " + (file.directory / "data").string());
    EXPECT_EQ(vars.expand("${BUILD_DIR}", error),
              (file.directory / "build" / "default").string());

    // Removing them from the file removes them.
    std::ofstream{file.path} << "{}";
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.userVariables.size(), 0);
}

TEST_CASE("run starts in the root if it is set without working_dir") {
    using namespace settings_schema_test;
    auto file = TemporaryFile{""};
    auto settings = ProjectSettings{};
    settings.root = file.directory;
    std::filesystem::create_directories(file.directory / "build" / "default");
    auto error = std::string{};

    settings.runCommand = "cd build/default ; ./medit"; // As before
    EXPECT_EQ(settings.runDirectory(settings.vars(), error), file.directory);

    settings.workingDir = "build/default";
    EXPECT_EQ(settings.runDirectory(settings.vars(), error),
              file.directory / "build" / "default");

    settings.workingDir.clear();
    settings.runCommand.clear(); // From the run target
    EXPECT_EQ(settings.runDirectory(settings.vars(), error),
              file.directory / "build" / "default");
    EXPECT_EQ(error, "");
}

TEST_CASE("the current configuration's settings go before the project's") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    auto file = TemporaryFile{R"({
        "build_type": "Debug",
        "build": "make",
        "tab_width": 3,
        "variables": {"X": "project"},
        "configurations": {
            "default": {},
            "release": {"build_type": "Release", "tab_width": 8,
                        "variables": {"X": "release"}}
        }
    })"};
    std::filesystem::create_directories(file.directory / "build" / "asan");
    std::ofstream{file.directory / "build" / "asan" / "CMakeCache.txt"};
    std::filesystem::create_directories(file.directory / "build" / "empty");

    auto settings = ProjectSettings{};
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.configurations.size(), 3);
    EXPECT_EQ(settings.configurations.at(0), "default");
    EXPECT_EQ(settings.configurations.at(1), "release");
    EXPECT_EQ(settings.configurations.at(2), "asan"); // build/asan
    EXPECT_EQ(settings.configuration, "default");
    EXPECT_EQ(settings.buildType, "Debug");

    ASSERT_EQ(
        ProjectSettings::storeState(settings.root, "configuration", "release"),
        "");
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.configuration, "release");
    EXPECT_EQ(settings.buildType, "Release");
    EXPECT_EQ(settings.buildCommand, "make"); // From the project
    EXPECT_EQ(settings.tabWidth, 3u);         // Not per configuration
    auto error = std::string{};
    EXPECT_EQ(settings.vars().expand("${X} ${BUILD_DIR}", error),
              "release " + (file.directory / "build" / "release").string());

    // A configuration that is gone: the default again.
    ASSERT_EQ(
        ProjectSettings::storeState(settings.root, "configuration", "gone"),
        "");
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.configuration, "default");
}

TEST_CASE("the per-user state keeps other projects and keys") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    EXPECT_EQ(ProjectSettings::storedState("/a", "configuration"), "");
    EXPECT_EQ(ProjectSettings::storeState("/a", "configuration", "x"), "");
    EXPECT_EQ(ProjectSettings::storeState("/a", "target", "t"), "");
    EXPECT_EQ(ProjectSettings::storeState("/b", "configuration", "y"), "");
    EXPECT_EQ(ProjectSettings::storedState("/a", "configuration"), "x");
    EXPECT_EQ(ProjectSettings::storedState("/a", "target"), "t");
    EXPECT_EQ(ProjectSettings::storedState("/b", "configuration"), "y");
    EXPECT_EQ(ProjectSettings::storeState("/a", "configuration", ""), "");
    EXPECT_EQ(ProjectSettings::storedState("/a", "configuration"), "");
    EXPECT_EQ(ProjectSettings::storedState("/a", "target"), "t");
}

TEST_CASE("CMake presets are configurations with their build directory") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    auto file = TemporaryFile{R"({
        "configurations": {"rel": {"build_type": "RelWithDebInfo"}}
    })"};
    std::ofstream{file.directory / "CMakePresets.json"} << R"({
        "configurePresets": [
            {"name": "dbg", "binaryDir": "${sourceDir}/out/dbg",
             "cacheVariables": {"CMAKE_BUILD_TYPE": "Debug"}},
            {"name": "rel", "binaryDir": "${sourceDir}/out/rel",
             "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"}}
        ]
    })";
    auto settings = ProjectSettings{};
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.configurations.size(), 2u); // rel, dbg
    EXPECT_EQ(settings.configuration, "rel");      // No "default": the first
    EXPECT_TRUE(settings.presetConfiguration);
    EXPECT_EQ(settings.buildType, "RelWithDebInfo"); // .medit.json goes first
    auto error = std::string{};
    EXPECT_EQ(settings.vars().expand("${BUILD_DIR}", error),
              (file.directory / "out" / "rel").string());

    ProjectSettings::storeState(settings.root, "configuration", "dbg");
    ASSERT_EQ(settings.load(file.path), true);
    EXPECT_EQ(settings.buildType, "Debug");
    EXPECT_EQ(settings.vars().expand("${BUILD_DIR}", error),
              (file.directory / "out" / "dbg").string());
}

TEST_CASE("a settings file that cannot be read still gives the root") {
    using namespace settings_schema_test;
    auto home = TemporaryHome{};
    auto file = TemporaryFile{R"({"build": "make",, })"};
    auto settings = ProjectSettings{};
    EXPECT_EQ(settings.load(file.path), false);
    EXPECT_EQ(settings.root, file.directory);
    auto error = std::string{};
    EXPECT_EQ(settings.vars().expand("${SOURCE_DIR}", error),
              file.directory.string());
}

TEST_CASE("without a root the variables are from the current directory") {
    auto settings = ProjectSettings{};
    auto error = std::string{};
    const auto vars = settings.vars();
    EXPECT_EQ(vars.expand("${SOURCE_DIR}", error),
              std::filesystem::current_path().string());
    EXPECT_EQ(vars.expand("${BUILD_DIR}", error),
              (std::filesystem::current_path() / "build" / "default").string());
}

TEST_SUIT_END
