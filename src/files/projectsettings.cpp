#include "projectsettings.h"
#include "config.h"
#include "core/meditlog.h"
#include "files/cmakemodel.h"
#include "files/settingsschema.h"
#include "text/startswith.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json/json.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

const auto projectListFilename = std::filesystem::path{"projects.txt"};

std::filesystem::path projectDirectory() {
    if (auto p = localConfigDirectory("project", true)) {
        return *p;
    }
    else {
        return "";
    };
}

/// ~/.config/medit/project/state.json: per user and project, by root.
std::filesystem::path statePath() {
    if (auto home = getenv("HOME"); home && *home) {
        return std::filesystem::path{home} / ".config/medit/project" /
               "state.json";
    }
    return {};
}

/// The names of build/NAME with a CMakeCache.txt, sorted.
std::vector<std::string> buildDirectoryConfigurations(
    const std::filesystem::path &root) {
    auto ret = std::vector<std::string>{};
    auto code = std::error_code{};
    for (auto it = std::filesystem::directory_iterator{root / "build", code};
         !code && it != std::filesystem::directory_iterator{};
         it.increment(code)) {
        if (std::filesystem::exists(it->path() / "CMakeCache.txt", code)) {
            ret.push_back(it->path().filename().string());
        }
    }
    std::sort(ret.begin(), ret.end());
    return ret;
}

[[maybe_unused]] std::string translateInclude(
    std::string flag, const std::filesystem::path &root) {
    if (starts_with(flag, "-I") && flag.size() > 2) {
        if (flag.at(2) != '/') {
            flag = "-I" + (root / flag.substr(2)).string();
        }
    }

    return flag;
}
} // namespace

namespace {

/// The global settings file's contents; an empty object without one
Json readGlobalSettings() {
    auto global = Json{Json::Object};
    if (auto path = globalSettingsPath();
        !path.empty() && std::filesystem::exists(path)) {
        try {
            auto file = std::ifstream{path};
            file >> global;
        }
        catch (std::exception &error) {
            logStatusMessage(path.string(), ": ", error.what());
        }
    }
    return global;
}

} // namespace

bool ProjectSettings::load(std::filesystem::path projectFile) {
    if (!std::filesystem::exists(projectFile)) {
        // Without a project file the global settings still apply.
        const auto global = readGlobalSettings();
        for (auto &setting : settingsSchema()) {
            if (!setting.global) {
                continue;
            }
            const auto value = settingValue(global, setting);
            if (auto error = setting.set(*this, value.value_or(""));
                !error.empty()) {
                logStatusMessage(error, " in ", globalSettingsPath());
            }
        }
        return false;
    }

    settingsPath = projectFile;

    auto json = Json{};
    try {
        auto file = std::ifstream{projectFile};
        if (!file.is_open()) {
            throw std::runtime_error{"could not open file " +
                                     projectFile.string()};
        }
        file >> json;
    }
    catch (Json::ParsingError &error) {
        logStatusMessage(projectFile.string(), ": ", error.what());
        // Still the project in that directory: commands need its root.
        if (root.empty()) {
            root = std::filesystem::absolute(projectFile).parent_path();
        }
        return false;
    }

    makeProjectAvailable(projectFile);

    if (auto it = json.find("root"); it != json.end()) {
        root = it->value;
    }
    else {
        if (projectFile.has_parent_path()) {
            root = std::filesystem::absolute(projectFile.parent_path());
        }
        else {
            root = findRoot(projectFile);
        }
    }

    // Where the project does not set them: the global settings.
    const auto global = readGlobalSettings();

    userVariables.clear();
    if (auto it = json.find("variables");
        it != json.end() && it->type == Json::Object) {
        for (auto &variable : *it) {
            const auto &builtIn = builtInVariables();
            if (std::find(builtIn.begin(), builtIn.end(), variable.name) !=
                builtIn.end()) {
                logStatusMessage("variables: ",
                                 variable.name,
                                 " is set by medit, in ",
                                 projectFile);
                continue;
            }
            userVariables[variable.name] = variable.value;
        }
    }

    // The configurations, and the current one's settings.
    configurations.clear();
    const Json *configurationJson = nullptr;
    auto add = [this](const std::string &name) {
        if (!name.empty() &&
            std::find(configurations.begin(), configurations.end(), name) ==
                configurations.end()) {
            configurations.push_back(name);
        }
    };
    auto configurationsJson = json.find("configurations");
    if (configurationsJson != json.end() &&
        configurationsJson->type == Json::Object) {
        for (auto &c : *configurationsJson) {
            add(c.name);
        }
    }
    auto presetError = std::string{};
    const auto presets = readCMakePresets(root, presetError);
    if (!presetError.empty()) {
        logStatusMessage(presetError);
    }
    for (auto &preset : presets) {
        add(preset.name);
    }
    for (auto &name : buildDirectoryConfigurations(root)) {
        add(name);
    }
    if (configurations.empty()) {
        configurations.push_back("default");
    }
    configuration = storedState(root, "configuration");
    if (std::find(configurations.begin(),
                  configurations.end(),
                  configuration) == configurations.end()) {
        configuration = std::find(configurations.begin(),
                                  configurations.end(),
                                  "default") != configurations.end()
                            ? "default"
                            : configurations.front();
    }
    if (configurationsJson != json.end() &&
        configurationsJson->type == Json::Object) {
        if (auto it = configurationsJson->find(configuration);
            it != configurationsJson->end() && it->type == Json::Object) {
            configurationJson = &*it;
            if (auto vars = it->find("variables");
                vars != it->end() && vars->type == Json::Object) {
                for (auto &variable : *vars) {
                    const auto &builtIn = builtInVariables();
                    if (std::find(builtIn.begin(),
                                  builtIn.end(),
                                  variable.name) == builtIn.end()) {
                        userVariables[variable.name] = variable.value;
                    }
                }
            }
        }
    }

    // Every setting is read again on each load, so that removing one from
    // the file resets it.
    for (auto &setting : settingsSchema()) {
        // The host's settings: never from the project's file (see
        // SettingInfo::hostOnly)
        if (setting.hostOnly) {
            const auto value = settingValue(global, setting);
            if (auto error = setting.set(*this, value.value_or(""));
                !error.empty()) {
                logStatusMessage(error, " in ", globalSettingsPath());
            }
            continue;
        }
        auto value = setting.perConfiguration && configurationJson
                         ? settingValue(*configurationJson, setting)
                         : std::nullopt;
        if (!value) {
            value = settingValue(json, setting);
        }
        if (!value && setting.global) {
            value = settingValue(global, setting);
        }
        if (auto error = setting.set(*this, value.value_or(""));
            !error.empty()) {
            logStatusMessage(error, " in ", projectFile);
        }
    }

    // A preset's build directory and type, unless the configuration sets
    // its own in .medit.json.
    presetConfiguration = false;
    for (auto &preset : presets) {
        if (preset.name != configuration) {
            continue;
        }
        presetConfiguration = true;
        auto own = [&](const char *key) {
            return configurationJson &&
                   configurationJson->find(key) != configurationJson->end();
        };
        if (!own("build_dir") && !preset.binaryDir.empty()) {
            buildDir = preset.binaryDir.string();
        }
        if (!own("build_type") && !preset.buildType.empty()) {
            buildType = preset.buildType;
        }
    }

    return true;
}

namespace {

/// `path`, created if it does not exist. Empty on an error, with `error`
/// saying why; `what` names the setting.
std::filesystem::path createdDirectory(std::filesystem::path path,
                                       const std::string &what,
                                       std::string &error) {
    path = std::filesystem::absolute(path).lexically_normal();
    auto code = std::error_code{};
    if (!std::filesystem::is_directory(path, code)) {
        std::filesystem::create_directories(path, code);
        if (code || !std::filesystem::is_directory(path)) {
            error = "could not create " + what + " " + path.string() +
                    (code ? ": " + code.message() : "");
            return {};
        }
    }
    return path;
}

} // namespace

std::string ProjectSettings::storedState(const std::filesystem::path &root,
                                         const std::string &key) {
    const auto path = statePath();
    auto code = std::error_code{};
    if (path.empty() || !std::filesystem::exists(path, code)) {
        return {};
    }
    try {
        auto file = std::ifstream{path};
        auto json = Json{};
        json.parse(file);
        auto project = json.find(root.string());
        if (project == json.end() || project->type != Json::Object) {
            return {};
        }
        if (auto it = project->find(key);
            it != project->end() && it->type == Json::String) {
            return it->value;
        }
    }
    catch (std::exception &error) {
        logStatusMessage(path.string(), ": ", error.what());
    }
    return {};
}

std::string ProjectSettings::storeState(const std::filesystem::path &root,
                                        const std::string &key,
                                        const std::string &value) {
    const auto path = statePath();
    if (path.empty()) {
        return "No home directory to store " + key + " in";
    }
    auto json = Json{Json::Object};
    auto code = std::error_code{};
    if (std::filesystem::exists(path, code)) {
        try {
            auto file = std::ifstream{path};
            json.parse(file);
        }
        catch (std::exception &) {
            json = Json{Json::Object}; // Only medit's own state: start over.
        }
        if (json.type != Json::Object) {
            json = Json{Json::Object};
        }
    }
    auto project = json.find(root.string());
    if (project == json.end() || project->type != Json::Object) {
        if (value.empty()) {
            return {};
        }
        auto &child = json[root.string()];
        child.type = Json::Object;
        project = json.find(root.string());
    }
    if (value.empty()) {
        if (project->find(key) != project->end()) {
            project->remove(key);
        }
    }
    else {
        (*project)[key].string(value);
    }

    std::filesystem::create_directories(path.parent_path(), code);
    const auto temporary = path.string() + ".tmp";
    {
        auto file = std::ofstream{temporary};
        file << json.stringify(4) << "\n";
        if (!file) {
            return "Could not write " + temporary;
        }
    }
    std::filesystem::rename(temporary, path, code);
    if (code) {
        return "Could not write " + path.string() + ": " + code.message();
    }
    return {};
}

const std::vector<std::string> &ProjectSettings::builtInVariables() {
    static const auto names = std::vector<std::string>{
        "PROJECT_DIR",
        "SOURCE_DIR",
        "CONFIGURATION",
        "BUILD_DIR",
        "BUILD_TYPE",
        "WORKING_DIR",
        "JOBS",
        "FILE",
        "TARGET",
        "TARGET_PATH",
        "TEST",
    };
    return names;
}

size_t ProjectSettings::defaultJobs() {
    return std::max<size_t>(1, std::thread::hardware_concurrency());
}

Variables ProjectSettings::vars() const {
    auto ret = Variables{};
    for (auto &[name, value] : userVariables) {
        ret.set(name, value);
    }
    // Without a project root (no settings file read): where medit runs.
    auto error = std::error_code{};
    ret.set(
        "PROJECT_DIR",
        (root.empty() ? std::filesystem::current_path(error) : root).string());
    ret.set("CONFIGURATION", configuration);
    ret.set("BUILD_TYPE", buildType.empty() ? "Debug" : buildType);
    ret.set("JOBS", std::to_string(buildJobs ? buildJobs : defaultJobs()));

    // The directories absolute, so that they mean the same from any working
    // directory; in this order, since each may use the one before.
    auto directory = [&](const char *name,
                         const std::string &value,
                         const char *defaultValue) {
        ret.set(name, value.empty() ? defaultValue : value);
        auto error = std::string{};
        auto path =
            ret.expandPath(ret.raw(name), ret.raw("PROJECT_DIR"), error);
        if (error.empty() && !path.empty()) {
            ret.set(name, path.string());
        }
        // Else left as written: expanding a command reports the error.
    };
    directory("SOURCE_DIR", sourceDir, "${PROJECT_DIR}");
    directory("BUILD_DIR", buildDir, "${PROJECT_DIR}/build/${CONFIGURATION}");
    directory("WORKING_DIR", workingDir, "${BUILD_DIR}");
    return ret;
}

std::filesystem::path ProjectSettings::workingDirectory(
    const Variables &vars, std::string &error) const {
    auto path = vars.expandPath("${WORKING_DIR}", root, error);
    if (!error.empty()) {
        return {};
    }
    if (!workingDir.empty()) {
        return createdDirectory(path, "working_dir", error);
    }
    // The default, the build directory, is made by the build.
    auto code = std::error_code{};
    if (!path.empty() && std::filesystem::is_directory(path, code)) {
        return path;
    }
    return root;
}

std::filesystem::path ProjectSettings::runDirectory(const Variables &vars,
                                                    std::string &error) const {
    if (runCommand.empty() || !workingDir.empty()) {
        return workingDirectory(vars, error);
    }
    return root;
}

std::filesystem::path ProjectSettings::debugWorkingDirectory(
    const Variables &vars, std::string &error) const {
    if (debug.workingDir.empty()) {
        return workingDirectory(vars, error);
    }
    auto path = vars.expandPath(debug.workingDir.string(), root, error);
    if (!error.empty()) {
        return {};
    }
    return createdDirectory(path, "debug.working_dir", error);
}

void ProjectSettings::save() {
    // TODO: Implement all of the settings

    auto json = Json{};

    if (settingsPath.empty()) {
        // Cannot save project
        return;
    }

    json["root"] = root;

    std::ofstream{settingsPath} << json;

    // TODO: Continue implementing this
}

std::filesystem::path ProjectSettings::findProject(
    std::filesystem::path fileInPath, bool createIfDoesNotExist) {
    auto projects = fetchRecentProjects();
    for (auto &project : projects) {
        if (fileInPath.parent_path().string().starts_with(
                project.settingsPath.string())) {
            return project.settingsPath;
        }
    }

    auto foundRoot = findRoot(fileInPath);
    if (foundRoot.empty()) {
        return {};
    }

    if (std::filesystem::exists(foundRoot / projectFileName)) {
        return foundRoot / projectFileName;
    }

    if (!createIfDoesNotExist) {
        return {};
    }
    return createAnonymousProject(foundRoot);
}

std::vector<ProjectSettings> ProjectSettings::fetchRecentProjects() {
    auto directory = projectDirectory();
    if (directory.empty()) {
        return {};
    }

    auto file = std::ifstream{directory / projectListFilename};
    auto list = std::vector<ProjectSettings>{};

    for (std::string line; std::getline(file, line);) {
        list.push_back({});
        auto &project = list.back();
        if (!project.load(line)) {
            list.pop_back();
        }
    }

    return list;
}

void ProjectSettings::makeProjectAvailable(std::filesystem::path path) {
    auto directory = projectDirectory();
    if (directory.empty()) {
        return;
    }

    auto list = std::vector<std::filesystem::path>{};

    {
        auto file = std::ifstream{directory / projectListFilename};

        for (std::string line; std::getline(file, line);) {
            auto path = std::filesystem::path{line};
            if (std::filesystem::exists(path)) {
                list.push_back(path);
            }
        }
    }

    if (std::find(list.begin(), list.end(), path) != list.end()) {
        // The project is already added
        return;
    }

    auto file = std::ofstream{directory / projectListFilename};

    list.insert(list.begin(), path);

    for (auto &item : list) {
        file << item.string() << "\n";
    }
}

std::filesystem::path ProjectSettings::findRoot(std::filesystem::path arg) {
    if (arg.empty()) {
        arg = std::filesystem::current_path();
    }
    auto path = std::filesystem::absolute(arg);

    while (!path.empty() && path != "/") {
        if (std::filesystem::exists(path / ProjectSettings::projectFileName)) {
            return path;
        }

        if (std::filesystem::exists(path / ".git")) {
            return path;
        }

        path = path.parent_path();
    }

    if (path.empty() || path == "/") {
        return {};
    }

    return arg.parent_path();
}

std::filesystem::path ProjectSettings::createAnonymousProject(
    std::filesystem::path root) {
    auto settings = ProjectSettings{};
    settings.settingsPath = (projectDirectory() / root.stem().string())
                                .replace_extension(projectExtension);
    settings.root = root;
    settings.save();
    settings.makeProjectAvailable(settings.settingsPath);
    return settings.settingsPath;
}
