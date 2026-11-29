#include "core/icommandrunner.h"
#include "core/ijobqueue.h"
#include "files/cmakemodel.h"
#include "files/runtargets.h"
#include "mls-unit-test/unittest.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace cmake_model_test {

struct Directory {
    std::filesystem::path path;

    Directory() {
        auto pattern =
            (std::filesystem::temp_directory_path() / "medit-cmake-test-XXXXXX")
                .string();
        if (!mkdtemp(pattern.data())) {
            throw std::runtime_error{"cannot create a directory"};
        }
        path = pattern;
    }

    ~Directory() {
        auto error = std::error_code{};
        std::filesystem::remove_all(path, error);
    }

    void write(const std::filesystem::path &name, const std::string &text) {
        std::filesystem::create_directories((path / name).parent_path());
        std::ofstream{path / name} << text;
    }
};

/// Runs each task at once.
class ImmediateQueue : public IJobQueue {
public:
    void addTask(std::function<void()> f) override {
        f();
    }
    void work(bool, std::function<void()>) override {}
    void start() override {}
    void stop() override {}
};

/// Answers ctest and "-l" with fixed output, and counts the runs.
class FakeRunner : public ICommandRunner {
public:
    std::string ctest;
    std::string list;
    std::vector<Command> commands;

    CommandResult run(const Command &command, const CommandOutput &) override {
        commands.push_back(command);
        auto result = CommandResult{};
        result.exitCode = 0;
        if (command.arguments.front() == "ctest") {
            result.output = ctest;
        }
        else if (command.arguments.back() == "-l") {
            result.output = list;
        }
        else {
            result.exitCode = 1;
        }
        return result;
    }
    std::unique_ptr<RunningCommand> start(Command,
                                          CommandOutput,
                                          DoneT) override {
        return nullptr;
    }
};

} // namespace cmake_model_test

TEST_SUIT_BEGIN(CMakeModel)

TEST_CASE("configure presets are read with what they inherit") {
    auto dir = cmake_model_test::Directory{};
    dir.write("CMakePresets.json", R"({
        "version": 3,
        "configurePresets": [
            {"name": "base", "hidden": true,
             "binaryDir": "${sourceDir}/out/${presetName}",
             "cacheVariables": {"CMAKE_BUILD_TYPE": "Debug"}},
            {"name": "debug", "inherits": "base"},
            {"name": "release", "inherits": ["base"],
             "cacheVariables": {
                 "CMAKE_BUILD_TYPE": {"type": "STRING", "value": "Release"}}}
        ]
    })");
    dir.write("CMakeUserPresets.json", R"({
        "configurePresets": [{"name": "mine", "binaryDir": "b/mine"}]
    })");
    auto error = std::string{};
    const auto presets = readCMakePresets(dir.path, error);
    EXPECT_EQ(error, "");
    ASSERT_EQ(presets.size(), 3u);
    EXPECT_EQ(presets.at(0).name, "debug");
    EXPECT_EQ(presets.at(0).binaryDir, dir.path / "out" / "debug");
    EXPECT_EQ(presets.at(0).buildType, "Debug");
    EXPECT_EQ(presets.at(1).name, "release");
    EXPECT_EQ(presets.at(1).binaryDir, dir.path / "out" / "release");
    EXPECT_EQ(presets.at(1).buildType, "Release");
    EXPECT_EQ(presets.at(2).name, "mine");
    EXPECT_EQ(presets.at(2).binaryDir, dir.path / "b" / "mine");
    EXPECT_EQ(presets.at(2).buildType, "");
}

TEST_CASE("no presets is no error, an unreadable file is") {
    auto dir = cmake_model_test::Directory{};
    auto error = std::string{};
    EXPECT_EQ(readCMakePresets(dir.path, error).size(), 0u);
    EXPECT_EQ(error, "");
    dir.write("CMakePresets.json", "{ not json");
    EXPECT_EQ(readCMakePresets(dir.path, error).size(), 0u);
    EXPECT_NE(error, "");
}

TEST_CASE("the File API query is written once") {
    auto dir = cmake_model_test::Directory{};
    EXPECT_EQ(writeCMakeQuery(dir.path / "build"), "");
    const auto query =
        dir.path / "build/.cmake/api/v1/query/client-medit/query.json";
    ASSERT_EQ(std::filesystem::exists(query), true);
    std::ofstream{query} << "kept";
    EXPECT_EQ(writeCMakeQuery(dir.path / "build"), "");
    auto file = std::ifstream{query};
    auto text = std::string{};
    file >> text;
    EXPECT_EQ(text, "kept");
}

TEST_CASE("executable targets are read from the newest reply") {
    auto dir = cmake_model_test::Directory{};
    const auto build = dir.path / "build";
    auto error = std::string{};
    EXPECT_EQ(readCMakeTargets(build, "Debug", error).size(), 0u);
    EXPECT_NE(error, ""); // Configure again.

    const auto reply = std::filesystem::path{"build/.cmake/api/v1/reply"};
    dir.write(reply / "index-2020.json", R"({"objects": []})");
    dir.write(reply / "index-2024.json",
              R"({"objects": [{"kind": "codemodel",
                               "jsonFile": "codemodel-v2-1.json"}]})");
    dir.write(reply / "codemodel-v2-1.json",
              R"({
        "paths": {"source": ")" +
                  dir.path.string() + R"(", "build": "x"},
        "configurations": [
            {"name": "Release", "targets": []},
            {"name": "Debug", "targets": [
                {"name": "lib", "jsonFile": "target-lib.json"},
                {"name": "tests", "jsonFile": "target-tests.json"},
                {"name": "app", "jsonFile": "target-app.json"}
            ]}
        ]
    })");
    dir.write(reply / "target-lib.json",
              R"({"name": "lib", "type": "STATIC_LIBRARY",
                  "artifacts": [{"path": "liblib.a"}]})");
    dir.write(reply / "target-app.json",
              R"({"name": "app", "type": "EXECUTABLE",
                  "artifacts": [{"path": "src/app"}],
                  "sources": [{"path": "src/main.cpp"}]})");
    dir.write(reply / "target-tests.json",
              R"({"name": "tests", "type": "EXECUTABLE",
                  "artifacts": [{"path": "/abs/tests"}]})");

    error.clear();
    const auto targets = readCMakeTargets(build, "Debug", error);
    EXPECT_EQ(error, "");
    ASSERT_EQ(targets.size(), 2u);
    EXPECT_EQ(targets.at(0).name, "app");
    EXPECT_EQ(targets.at(0).command.at(0), (build / "src/app").string());
    ASSERT_EQ(targets.at(0).sources.size(), 1u);
    EXPECT_EQ(targets.at(0).sources.at(0), dir.path / "src/main.cpp");
    EXPECT_EQ(targets.at(1).name, "tests");
    EXPECT_EQ(targets.at(1).command.at(0), "/abs/tests");

    // Another build type: no targets in it here.
    EXPECT_EQ(readCMakeTargets(build, "Release", error).size(), 0u);
}

TEST_CASE("ctest's tests are read with their working directories") {
    auto error = std::string{};
    const auto tests = parseCTestJson(R"({
        "kind": "ctestInfo",
        "tests": [
            {"name": "json_test", "command": ["/b/json_test"],
             "properties": [{"name": "WORKING_DIRECTORY", "value": "/b"}]},
            {"name": "not_built"},
            {"name": "medit_tests", "command": ["/b/medit_tests", "-x"]}
        ]
    })",
                                      error);
    EXPECT_EQ(error, "");
    ASSERT_EQ(tests.size(), 2u);
    EXPECT_EQ(tests.at(0).kind, RunTarget::Test);
    EXPECT_EQ(tests.at(0).test, "json_test");
    EXPECT_EQ(tests.at(0).workingDirectory, "/b");
    EXPECT_EQ(tests.at(1).command.size(), 2u);
    EXPECT_EQ(tests.at(1).workingDirectory, "");
}

TEST_CASE("mls-unit-test suites and cases are listed below their test") {
    auto test = RunTarget{};
    test.kind = RunTarget::Test;
    test.id = "medit_tests";
    test.name = "medit_tests";
    test.test = "medit_tests";
    test.command = {"/b/medit_tests"};
    test.workingDirectory = "/b/test";
    const auto list =
        parseMlsUnitTestList("could not bind to non existing command x\n"
                             "available tests:\n"
                             "Test Suit: Variables\n"
                             "    known variables are replaced\n"
                             "    a cycle is an error\n"
                             "Test Suit: Off\n"
                             "    disabled\n",
                             test);
    ASSERT_EQ(list.size(), 4u);
    EXPECT_EQ(list.at(0).kind, RunTarget::TestSuite);
    EXPECT_EQ(list.at(0).id, "medit_tests/Variables");
    EXPECT_EQ(list.at(0).command.size(), 2u);
    EXPECT_EQ(list.at(0).command.at(1), "Variables");
    EXPECT_EQ(list.at(0).workingDirectory, "/b/test");
    EXPECT_EQ(list.at(1).kind, RunTarget::TestCase);
    EXPECT_EQ(list.at(1).name, "known variables are replaced");
    EXPECT_EQ(list.at(1).command.at(2), "--test");
    EXPECT_EQ(list.at(1).command.at(3), "known variables are replaced");
    EXPECT_EQ(list.at(3).name, "Off");

    EXPECT_EQ(parseMlsUnitTestList("usage: x\n", test).size(), 0u);
}

TEST_CASE("command lines quote what the shell would split") {
    EXPECT_EQ(shellCommandLine(
                  {"/b/medit_tests", "Variables", "--test", "it's a case"}),
              "/b/medit_tests Variables --test 'it'\\''s a case'");
    EXPECT_EQ(shellCommandLine({"a", ""}), "a ''");
}

TEST_CASE("run targets: tests with their suites, then other programs") {
    using namespace cmake_model_test;
    auto dir = Directory{};
    const auto build = dir.path / "build";
    const auto reply = std::filesystem::path{"build/.cmake/api/v1/reply"};
    dir.write("build/CMakeCache.txt", "");
    dir.write(reply / "index-1.json",
              R"({"objects": [{"kind": "codemodel", "jsonFile": "cm.json"}]})");
    dir.write(reply / "cm.json", R"({"configurations": [{"name": "Debug",
        "targets": [{"name": "app", "jsonFile": "app.json"},
                    {"name": "tests", "jsonFile": "tests.json"}]}]})");
    dir.write(reply / "app.json", R"({"name": "app", "type": "EXECUTABLE",
        "artifacts": [{"path": "app"}]})");
    dir.write(reply / "tests.json", R"({"name": "tests", "type": "EXECUTABLE",
        "artifacts": [{"path": "tests"}], "sources": [{"path": "/s/t.cpp"}]})");

    auto runner = FakeRunner{};
    runner.ctest = R"({"tests": [{"name": "unit", "command": [")" +
                   (build / "tests").string() + R"("]}]})";
    runner.list = "available tests:\nTest Suit: A\n    one\n";
    auto queue = ImmediateQueue{};
    auto targets = RunTargets{runner, queue, queue};
    auto changes = 0;
    auto handle = targets.subscribe([&] { ++changes; });

    targets.refresh(build, "Debug");
    EXPECT_EQ(changes, 1);
    ASSERT_EQ(targets.targets().size(), 2u);
    EXPECT_EQ(targets.targets().at(0).id, "unit"); // The test, with sources
    EXPECT_EQ(targets.targets().at(0).sources.size(), 1u);
    EXPECT_EQ(targets.targets().at(1).id, "app"); // tests is the test
    // The query for the next configure.
    EXPECT_TRUE(std::filesystem::exists(
        build / ".cmake/api/v1/query/client-medit/query.json"));

    targets.listSuites("unit");
    EXPECT_EQ(changes, 2);
    ASSERT_EQ(targets.targets().size(), 4u);
    EXPECT_EQ(targets.targets().at(1).id, "unit/A");
    EXPECT_EQ(targets.targets().at(2).id, "unit/A/one");
    EXPECT_EQ(targets.targets().at(3).id, "app");
    ASSERT_NE(targets.find("unit/A/one"), nullptr);
    EXPECT_EQ(targets.find("unit/A/one")->kind, RunTarget::TestCase);

    // Listed once; the same result again changes nothing.
    const auto runs = runner.commands.size();
    targets.listSuites("unit");
    targets.refresh(build, "Debug");
    EXPECT_EQ(changes, 2);
    EXPECT_EQ(runner.commands.size(), runs + 1); // Only ctest again

    // Not built: no targets, and why.
    targets.refresh(dir.path / "other", "Debug");
    EXPECT_EQ(targets.targets().size(), 0u);
    EXPECT_NE(targets.error(), "");
}

TEST_SUIT_END
