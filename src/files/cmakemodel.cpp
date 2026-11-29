#include "files/cmakemodel.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <json/json.h>
#include <map>
#include <set>
#include <sstream>

namespace {

/// The child `name` of `json`, if it is an object with it.
const Json *cmakeChild(const Json &json, std::string_view name) {
    if (json.type != Json::Object) {
        return nullptr;
    }
    auto it = json.find(std::string{name});
    return it == json.end() ? nullptr : &*it;
}

std::string cmakeText(const Json &json, std::string_view name) {
    auto *c = cmakeChild(json, name);
    return c && c->type == Json::String ? c->value : std::string{};
}

std::optional<Json> cmakeReadJson(const std::filesystem::path &path,
                                  std::string &error) {
    auto code = std::error_code{};
    if (!std::filesystem::exists(path, code)) {
        return std::nullopt;
    }
    try {
        auto file = std::ifstream{path};
        auto json = Json{};
        json.parse(file);
        return json;
    }
    catch (std::exception &e) {
        error = path.string() + ": " + e.what();
        return std::nullopt;
    }
}

struct RawPreset {
    std::string name;
    bool hidden = false;
    std::vector<std::string> inherits;
    std::string binaryDir;
    std::optional<std::string> buildType;
};

std::string cmakeReplaceAll(std::string value,
                            const std::string &from,
                            const std::string &to) {
    for (auto pos = value.find(from); pos != std::string::npos;
         pos = value.find(from, pos + to.size())) {
        value.replace(pos, from.size(), to);
    }
    return value;
}

void readPresetFile(const std::filesystem::path &path,
                    std::vector<RawPreset> &presets,
                    std::string &error) {
    auto json = cmakeReadJson(path, error);
    if (!json) {
        return;
    }
    auto *list = cmakeChild(*json, "configurePresets");
    if (!list || list->type != Json::Array) {
        return;
    }
    for (auto &p : *list) {
        auto preset = RawPreset{};
        preset.name = cmakeText(p, "name");
        if (preset.name.empty()) {
            continue;
        }
        if (auto *hidden = cmakeChild(p, "hidden")) {
            preset.hidden = hidden->value == "true";
        }
        if (auto *inherits = cmakeChild(p, "inherits")) {
            if (inherits->type == Json::String) {
                preset.inherits.push_back(inherits->value);
            }
            else if (inherits->type == Json::Array) {
                for (auto &i : *inherits) {
                    preset.inherits.push_back(i.value);
                }
            }
        }
        preset.binaryDir = cmakeText(p, "binaryDir");
        if (auto *cache = cmakeChild(p, "cacheVariables")) {
            if (auto *type = cmakeChild(*cache, "CMAKE_BUILD_TYPE")) {
                // A string, or {"type": "STRING", "value": "Debug"}.
                preset.buildType = type->type == Json::Object
                                       ? cmakeText(*type, "value")
                                       : type->value;
            }
        }
        presets.push_back(std::move(preset));
    }
}

/// `name` with what it inherits filled in; the first parent wins.
RawPreset resolvePreset(const std::string &name,
                        const std::map<std::string, const RawPreset *> &byName,
                        std::set<std::string> &visiting) {
    auto it = byName.find(name);
    if (it == byName.end() || visiting.count(name)) {
        return {};
    }
    visiting.insert(name);
    auto ret = *it->second;
    for (auto &parentName : it->second->inherits) {
        auto parent = resolvePreset(parentName, byName, visiting);
        if (ret.binaryDir.empty()) {
            ret.binaryDir = parent.binaryDir;
        }
        if (!ret.buildType) {
            ret.buildType = parent.buildType;
        }
    }
    visiting.erase(name);
    return ret;
}

bool needsQuotes(const std::string &argument) {
    if (argument.empty()) {
        return true;
    }
    return std::any_of(argument.begin(), argument.end(), [](char c) {
        return !(std::isalnum(static_cast<unsigned char>(c)) ||
                 std::string_view{"/._-+=:,@%"}.find(c) !=
                     std::string_view::npos);
    });
}

} // namespace

std::vector<CMakePreset> readCMakePresets(
    const std::filesystem::path &sourceDir, std::string &error) {
    auto raw = std::vector<RawPreset>{};
    readPresetFile(sourceDir / "CMakePresets.json", raw, error);
    readPresetFile(sourceDir / "CMakeUserPresets.json", raw, error);
    auto byName = std::map<std::string, const RawPreset *>{};
    for (auto &p : raw) {
        byName.emplace(p.name, &p);
    }

    auto ret = std::vector<CMakePreset>{};
    for (auto &p : raw) {
        if (p.hidden) {
            continue;
        }
        auto visiting = std::set<std::string>{};
        auto resolved = resolvePreset(p.name, byName, visiting);
        auto preset = CMakePreset{};
        preset.name = p.name;
        preset.buildType = resolved.buildType.value_or("");
        if (!resolved.binaryDir.empty()) {
            auto dir = resolved.binaryDir;
            dir = cmakeReplaceAll(dir, "${sourceDir}", sourceDir.string());
            dir = cmakeReplaceAll(
                dir, "${sourceParentDir}", sourceDir.parent_path().string());
            dir = cmakeReplaceAll(
                dir, "${sourceDirName}", sourceDir.filename().string());
            dir = cmakeReplaceAll(dir, "${presetName}", p.name);
            auto path = std::filesystem::path{dir};
            if (path.is_relative()) {
                path = sourceDir / path;
            }
            preset.binaryDir = path.lexically_normal();
        }
        ret.push_back(std::move(preset));
    }
    return ret;
}

std::string writeCMakeQuery(const std::filesystem::path &buildDir) {
    const auto directory = buildDir / ".cmake/api/v1/query/client-medit";
    const auto path = directory / "query.json";
    auto code = std::error_code{};
    if (std::filesystem::exists(path, code)) {
        return {};
    }
    std::filesystem::create_directories(directory, code);
    if (code) {
        return "Could not create " + directory.string() + ": " + code.message();
    }
    auto file = std::ofstream{path};
    file << R"({"requests": [{"kind": "codemodel", "version": 2}]})"
         << "\n";
    if (!file) {
        return "Could not write " + path.string();
    }
    return {};
}

std::vector<RunTarget> readCMakeTargets(const std::filesystem::path &buildDir,
                                        const std::string &buildType,
                                        std::string &error) {
    const auto reply = buildDir / ".cmake/api/v1/reply";
    auto index = std::filesystem::path{};
    auto code = std::error_code{};
    for (auto it = std::filesystem::directory_iterator{reply, code};
         !code && it != std::filesystem::directory_iterator{};
         it.increment(code)) {
        const auto name = it->path().filename().string();
        // index-<time>.json: the newest has the largest name.
        if (name.starts_with("index-") && name.ends_with(".json") &&
            (index.empty() || name > index.filename().string())) {
            index = it->path();
        }
    }
    if (index.empty()) {
        error = "No targets: configure " + buildDir.string() + " again";
        return {};
    }

    auto indexJson = cmakeReadJson(index, error);
    if (!indexJson) {
        return {};
    }
    auto codemodelFile = std::string{};
    if (auto *objects = cmakeChild(*indexJson, "objects")) {
        for (auto &object : *objects) {
            if (cmakeText(object, "kind") == "codemodel") {
                codemodelFile = cmakeText(object, "jsonFile");
            }
        }
    }
    if (codemodelFile.empty()) {
        error = "No code model in " + index.string();
        return {};
    }
    auto codemodel = cmakeReadJson(reply / codemodelFile, error);
    if (!codemodel) {
        return {};
    }
    auto sourceDir = std::filesystem::path{};
    if (auto *paths = cmakeChild(*codemodel, "paths")) {
        sourceDir = cmakeText(*paths, "source");
    }

    const Json *configuration = nullptr;
    if (auto *configurations = cmakeChild(*codemodel, "configurations")) {
        for (auto &c : *configurations) {
            if (!configuration || cmakeText(c, "name") == buildType) {
                configuration = &c;
            }
        }
    }
    if (!configuration) {
        return {};
    }

    auto ret = std::vector<RunTarget>{};
    auto *targets = cmakeChild(*configuration, "targets");
    if (!targets) {
        return ret;
    }
    for (auto &t : *targets) {
        auto target = cmakeReadJson(reply / cmakeText(t, "jsonFile"), error);
        if (!target || cmakeText(*target, "type") != "EXECUTABLE") {
            continue;
        }
        auto run = RunTarget{};
        run.kind = RunTarget::Executable;
        run.name = cmakeText(*target, "name");
        run.id = run.name;
        if (auto *artifacts = cmakeChild(*target, "artifacts")) {
            for (auto &artifact : *artifacts) {
                auto path = std::filesystem::path{cmakeText(artifact, "path")};
                if (path.is_relative()) {
                    path = buildDir / path;
                }
                run.command = {path.lexically_normal().string()};
                break;
            }
        }
        if (run.command.empty()) {
            continue;
        }
        if (auto *sources = cmakeChild(*target, "sources")) {
            for (auto &source : *sources) {
                auto path = std::filesystem::path{cmakeText(source, "path")};
                if (path.is_relative()) {
                    path = sourceDir / path;
                }
                run.sources.push_back(path.lexically_normal());
            }
        }
        ret.push_back(std::move(run));
    }
    std::sort(ret.begin(), ret.end(), [](auto &a, auto &b) {
        return a.name < b.name;
    });
    return ret;
}

std::vector<RunTarget> parseCTestJson(std::string_view jsonText,
                                      std::string &error) {
    auto json = Json{};
    try {
        json = Json::Parse(std::string{jsonText});
    }
    catch (std::exception &e) {
        error = std::string{"ctest: "} + e.what();
        return {};
    }
    auto ret = std::vector<RunTarget>{};
    auto *tests = cmakeChild(json, "tests");
    if (!tests) {
        return ret;
    }
    for (auto &t : *tests) {
        auto run = RunTarget{};
        run.kind = RunTarget::Test;
        run.name = cmakeText(t, "name");
        run.id = run.name;
        run.test = run.name;
        if (auto *command = cmakeChild(t, "command")) {
            for (auto &argument : *command) {
                run.command.push_back(argument.value);
            }
        }
        if (auto *properties = cmakeChild(t, "properties")) {
            for (auto &property : *properties) {
                if (cmakeText(property, "name") == "WORKING_DIRECTORY") {
                    run.workingDirectory = cmakeText(property, "value");
                }
            }
        }
        if (run.name.empty() || run.command.empty()) {
            continue; // E.g. a test whose program is not built.
        }
        ret.push_back(std::move(run));
    }
    return ret;
}

std::vector<RunTarget> parseMlsUnitTestList(std::string_view output,
                                            const RunTarget &test) {
    auto ret = std::vector<RunTarget>{};
    auto lines = std::istringstream{std::string{output}};
    auto line = std::string{};
    auto known = false;
    auto suite = std::string{};
    while (std::getline(lines, line)) {
        if (line == "available tests:") {
            known = true;
            continue;
        }
        if (!known) {
            continue; // Another program's output, or noise before it.
        }
        constexpr auto suitePrefix = std::string_view{"Test Suit: "};
        if (line.starts_with(suitePrefix)) {
            suite = line.substr(suitePrefix.size());
            auto run = test;
            run.kind = RunTarget::TestSuite;
            run.name = suite;
            run.id = test.id + "/" + suite;
            run.command.push_back(suite);
            ret.push_back(std::move(run));
            continue;
        }
        if (suite.empty() || !line.starts_with("    ")) {
            continue;
        }
        auto name = line.substr(4);
        if (name == "disabled") {
            continue;
        }
        auto run = test;
        run.kind = RunTarget::TestCase;
        run.name = name;
        run.id = test.id + "/" + suite + "/" + name;
        run.command.push_back(suite);
        run.command.push_back("--case"); // The exact name
        run.command.push_back(name);
        ret.push_back(std::move(run));
    }
    return ret;
}

std::string shellCommandLine(const std::vector<std::string> &command) {
    auto ret = std::string{};
    for (auto &argument : command) {
        if (!ret.empty()) {
            ret += ' ';
        }
        if (!needsQuotes(argument)) {
            ret += argument;
            continue;
        }
        ret += '\'';
        for (char c : argument) {
            if (c == '\'') {
                ret += "'\\''";
            }
            else {
                ret += c;
            }
        }
        ret += '\'';
    }
    return ret;
}
