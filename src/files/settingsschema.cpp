#include "files/settingsschema.h"
#include "files/projectsettings.h"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <json/json.h>
#include <sstream>

namespace {

std::vector<std::string> split(const std::string &key) {
    auto ret = std::vector<std::string>{};
    auto start = size_t{0};
    for (auto dot = key.find('.'); dot != std::string::npos;
         dot = key.find('.', start)) {
        ret.push_back(key.substr(start, dot - start));
        start = dot + 1;
    }
    ret.push_back(key.substr(start));
    return ret;
}

/// The number in `text`, if all of it is one from `min` to `max`.
std::optional<size_t> parseNumber(const std::string &text,
                                  size_t min,
                                  size_t max) {
    auto value = size_t{};
    const auto *end = text.data() + text.size();
    auto [ptr, error] = std::from_chars(text.data(), end, value);
    if (text.empty() || error != std::errc{} || ptr != end || value < min ||
        value > max) {
        return std::nullopt;
    }
    return value;
}

SettingInfo text(std::string key,
                 std::string section,
                 std::string description,
                 std::string ProjectSettings::*member) {
    auto ret = SettingInfo{};
    ret.key = std::move(key);
    ret.section = std::move(section);
    ret.description = std::move(description);
    ret.set = [member](ProjectSettings &settings, const std::string &value) {
        settings.*member = value;
        return std::string{};
    };
    return ret;
}

std::vector<SettingInfo> createSchema() {
    auto ret = std::vector<SettingInfo>{};

    auto tabWidth = SettingInfo{};
    tabWidth.key = "tab_width";
    tabWidth.section = "Editor";
    tabWidth.type = SettingInfo::Type::Number;
    tabWidth.defaultValue = "4";
    tabWidth.min = 1;
    tabWidth.max = 16;
    tabWidth.description = "Columns between tab stops.";
    tabWidth.global = true;
    tabWidth.set = [](ProjectSettings &settings, const std::string &value) {
        settings.tabWidth = 0;
        if (value.empty()) {
            return std::string{};
        }
        auto number = parseNumber(value, 1, 16);
        if (!number) {
            return std::string{"tab_width is not a number from 1 to 16"};
        }
        settings.tabWidth = *number;
        return std::string{};
    };
    ret.push_back(std::move(tabWidth));

    auto movement = SettingInfo{};
    movement.key = "vertical_movement";
    movement.section = "Editor";
    movement.type = SettingInfo::Type::Choice;
    movement.defaultValue = "column";
    movement.choices = {"column", "character"};
    movement.description = "How j and k move: keep the screen column, or "
                           "the character's place on the line.";
    movement.global = true;
    movement.set = [](ProjectSettings &settings, const std::string &value) {
        settings.verticalMovement = value;
        return std::string{};
    };
    ret.push_back(std::move(movement));

    auto keymap = SettingInfo{};
    keymap.key = "keymap";
    keymap.section = "Editor";
    keymap.type = SettingInfo::Type::Choice;
    keymap.defaultValue = "vim";
    keymap.choices = {"vim", "human"};
    keymap.description = "vim: vim's modes (normal, insert, visual). human: "
                         "typing types, as in an ordinary editor; medit's "
                         "shortcuts work in both. Also switch_vim_mode.";
    keymap.global = true;
    keymap.set = [](ProjectSettings &settings, const std::string &value) {
        settings.keymap = value;
        return std::string{};
    };
    ret.push_back(std::move(keymap));

    auto closeBrace = SettingInfo{};
    closeBrace.key = "auto_close_brace";
    closeBrace.section = "Editor";
    closeBrace.type = SettingInfo::Type::Choice;
    closeBrace.defaultValue = "on";
    closeBrace.choices = {"on", "off"};
    closeBrace.description = "Enter after a { adds the } it lacks (when the "
                             "file has more { than }) on a line of its own.";
    closeBrace.global = true;
    closeBrace.set = [](ProjectSettings &settings, const std::string &value) {
        settings.autoCloseBrace = value;
        return std::string{};
    };
    ret.push_back(std::move(closeBrace));

    auto ctrlKeys = SettingInfo{};
    ctrlKeys.key = "ctrl_keys";
    ctrlKeys.section = "Editor";
    ctrlKeys.type = SettingInfo::Type::Choice;
    ctrlKeys.defaultValue = "medit";
    ctrlKeys.choices = {"medit", "vim"};
    ctrlKeys.description = "Which Ctrl+key goes first: medit's shortcut "
                           "(Ctrl+A select all, Ctrl+S save, ...) or vim's.";
    ctrlKeys.global = true;
    ctrlKeys.set = [](ProjectSettings &settings, const std::string &value) {
        settings.ctrlKeys = value;
        return std::string{};
    };
    ret.push_back(std::move(ctrlKeys));

    // Commands and paths may use ${NAME} variables, and differ between
    // configurations.
    auto perConfiguration = [&ret](SettingInfo setting) {
        setting.perConfiguration = true;
        ret.push_back(std::move(setting));
    };
    perConfiguration(text("configure",
                          "Build",
                          "Configures the build directory, run in "
                          "${PROJECT_DIR}. A build runs it first if "
                          "${BUILD_DIR} has no CMakeCache.txt.",
                          &ProjectSettings::configureCommand));
    perConfiguration(text("build",
                          "Build",
                          "The build command, run in ${PROJECT_DIR}.",
                          &ProjectSettings::buildCommand));
    perConfiguration(text("test",
                          "Build",
                          "Runs the tests, in ${PROJECT_DIR}.",
                          &ProjectSettings::testCommand));
    perConfiguration(text("run",
                          "Build",
                          "The run command: in ${PROJECT_DIR}, or in "
                          "${WORKING_DIR} if working_dir is set.",
                          &ProjectSettings::runCommand));

    perConfiguration(text("source_dir",
                          "Paths",
                          "${SOURCE_DIR}: the top CMakeLists.txt. Default "
                          "${PROJECT_DIR}.",
                          &ProjectSettings::sourceDir));
    {
        auto jobs = SettingInfo{};
        jobs.key = "build_jobs";
        jobs.section = "Paths";
        jobs.type = SettingInfo::Type::Number;
        jobs.defaultValue = std::to_string(ProjectSettings::defaultJobs());
        jobs.min = 1;
        jobs.max = 1024;
        jobs.description = "${JOBS}: the build's parallel jobs (cmake --build "
                           "-j). Default the hardware threads.";
        jobs.global = true;
        jobs.perConfiguration = true;
        jobs.set = [](ProjectSettings &settings, const std::string &value) {
            settings.buildJobs = 0;
            if (value.empty()) {
                return std::string{};
            }
            auto number = parseNumber(value, 1, 1024);
            if (!number) {
                return std::string{"build_jobs is not a number from 1 to 1024"};
            }
            settings.buildJobs = *number;
            return std::string{};
        };
        ret.push_back(std::move(jobs));
    }
    perConfiguration(text("build_dir",
                          "Paths",
                          "${BUILD_DIR}: the build tree. Default "
                          "${PROJECT_DIR}/build/${CONFIGURATION}.",
                          &ProjectSettings::buildDir));
    perConfiguration(text("build_type",
                          "Paths",
                          "${BUILD_TYPE}: CMAKE_BUILD_TYPE. Default Debug.",
                          &ProjectSettings::buildType));
    perConfiguration(text("working_dir",
                          "Paths",
                          "${WORKING_DIR}: where run, test and debug start "
                          "(created if missing). Default ${BUILD_DIR}.",
                          &ProjectSettings::workingDir));

    auto debugCommand = SettingInfo{};
    debugCommand.key = "debug.command";
    debugCommand.section = "Debug";
    debugCommand.description = "The program the debugger starts.";
    debugCommand.perConfiguration = true;
    debugCommand.set = [](ProjectSettings &settings, const std::string &value) {
        settings.debug.command = value;
        return std::string{};
    };
    ret.push_back(std::move(debugCommand));

    auto debugDirectory = SettingInfo{};
    debugDirectory.key = "debug.working_dir";
    debugDirectory.section = "Debug";
    debugDirectory.description =
        "Where the debugged program runs (created if missing). Default "
        "${WORKING_DIR}.";
    debugDirectory.perConfiguration = true;
    debugDirectory.set = [](ProjectSettings &settings,
                            const std::string &value) {
        settings.debug.workingDir = std::filesystem::path{value};
        return std::string{};
    };
    ret.push_back(std::move(debugDirectory));

    auto projectFiles = SettingInfo{};
    projectFiles.key = "project_files";
    projectFiles.section = "Files";
    projectFiles.type = SettingInfo::Type::Choice;
    projectFiles.defaultValue = "git";
    projectFiles.choices = {"git", "all"};
    projectFiles.description =
        "The project's files, for the tree, Ctrl+O and find in project. git: "
        "those Git knows about and new ones it does not ignore (all files "
        "without Git). all: every file in the directory, ignored ones too.";
    projectFiles.set = [](ProjectSettings &settings, const std::string &value) {
        settings.projectFiles = value;
        return std::string{};
    };
    ret.push_back(std::move(projectFiles));

    auto autosave = SettingInfo{};
    autosave.key = "autosave";
    autosave.section = "Files";
    autosave.type = SettingInfo::Type::Choice;
    autosave.defaultValue = "on";
    autosave.choices = {"off", "on"};
    autosave.description = "Save changed files a while after the last edit "
                           "(not formatted). A save that fails is shown in "
                           "the status line.";
    autosave.global = true;
    autosave.set = [](ProjectSettings &settings, const std::string &value) {
        settings.autosave = value;
        return std::string{};
    };
    ret.push_back(std::move(autosave));

    auto delay = SettingInfo{};
    delay.key = "autosave_delay";
    delay.section = "Files";
    delay.type = SettingInfo::Type::Number;
    delay.defaultValue = "2";
    delay.min = 1;
    delay.max = 3600;
    delay.description = "Seconds after the last edit before autosave saves.";
    delay.global = true;
    delay.set = [](ProjectSettings &settings, const std::string &value) {
        settings.autosaveDelay = 0;
        if (value.empty()) {
            return std::string{};
        }
        auto number = parseNumber(value, 1, 3600);
        if (!number) {
            return std::string{"autosave_delay is not a number from 1 to 3600"};
        }
        settings.autosaveDelay = *number;
        return std::string{};
    };
    ret.push_back(std::move(delay));

    auto wheel = SettingInfo{};
    wheel.key = "wheel_lines";
    wheel.section = "Display";
    wheel.type = SettingInfo::Type::Number;
    wheel.defaultValue = "3";
    wheel.min = 1;
    wheel.max = 50;
    wheel.description = "Lines a step of the mouse wheel scrolls.";
    wheel.global = true;
    wheel.set = [](ProjectSettings &settings, const std::string &value) {
        settings.wheelLines = 0;
        if (value.empty()) {
            return std::string{};
        }
        auto number = parseNumber(value, 1, 50);
        if (!number) {
            return std::string{"wheel_lines is not a number from 1 to 50"};
        }
        settings.wheelLines = *number;
        return std::string{};
    };
    ret.push_back(std::move(wheel));

    auto signs = SettingInfo{};
    signs.key = "signs";
    signs.section = "Display";
    signs.type = SettingInfo::Type::Choice;
    signs.defaultValue = "unicode";
    signs.choices = {"unicode", "ascii"};
    signs.description = "The signs left of the line numbers and the tree's "
                        "folders: symbols (● ✖ ▲ ▶ ▸), or letters (B E W > "
                        "v) where a terminal or font lacks the symbols or "
                        "draws them two columns wide.";
    signs.global = true;
    signs.set = [](ProjectSettings &settings, const std::string &value) {
        settings.signs = value;
        return std::string{};
    };
    ret.push_back(std::move(signs));

    auto limit = SettingInfo{};
    limit.key = "column_limit";
    limit.section = "Display";
    limit.type = SettingInfo::Type::Number;
    limit.defaultValue = "80";
    limit.min = 0;
    limit.max = 1000;
    limit.description = "The column after which the text area is shaded and "
                        "long lines wrap; 0 for none (they wrap at the edge).";
    limit.global = true;
    limit.set = [](ProjectSettings &settings, const std::string &value) {
        settings.columnLimit.reset();
        if (value.empty()) {
            return std::string{};
        }
        auto number = parseNumber(value, 0, 1000);
        if (!number) {
            return std::string{"column_limit is not a number from 0 to 1000"};
        }
        settings.columnLimit = *number;
        return std::string{};
    };
    ret.push_back(std::move(limit));

    auto blame = SettingInfo{};
    blame.key = "git_blame";
    blame.section = "Display";
    blame.type = SettingInfo::Type::Choice;
    blame.defaultValue = "off";
    blame.choices = {"off", "on"};
    blame.description = "Who last changed the cursor's line, when and why "
                        "(git blame), right in the status line where the "
                        "window is wide enough. Also toggle_git_blame.";
    blame.global = true;
    blame.set = [](ProjectSettings &settings, const std::string &value) {
        settings.gitBlame = value;
        return std::string{};
    };
    ret.push_back(std::move(blame));

    // Sharing a session (share; docs/collaboration-design.md)
    auto text = [&ret](std::string key,
                       std::string description,
                       std::string ProjectSettings::*field) {
        auto info = SettingInfo{};
        info.key = std::move(key);
        info.section = "Sharing";
        info.type = SettingInfo::Type::Text;
        info.description = std::move(description);
        info.global = true;
        info.hostOnly = true;
        info.set = [field](ProjectSettings &settings,
                           const std::string &value) {
            settings.*field = value;
            return std::string{};
        };
        ret.push_back(std::move(info));
    };
    text("share_ssh_host",
         "Where share opens its tunnel (ssh's destination, as you@server), "
         "for a reverse proxy there; empty: no tunnel, served on localhost.",
         &ProjectSettings::shareSshHost);
    text("share_remote_socket",
         "The socket on that host the tunnel opens, which the proxy passes "
         "on to (as /run/medit/you.sock).",
         &ProjectSettings::shareRemoteSocket);
    text("share_url",
         "The address others open (as https://server/medit/); the token is "
         "added.",
         &ProjectSettings::shareUrl);
    text("share_allowed_paths",
         "More folders that guests of a shared session may reach, besides "
         "the project, separated by ':'; ~ is your home, a relative one is "
         "from the project's root.",
         &ProjectSettings::shareAllowedPaths);
    text("web_root",
         "The browser client's files, which share serves "
         "(build/emscripten/client; see docs/build.md).",
         &ProjectSettings::webRoot);

    auto port = SettingInfo{};
    port.key = "share_port";
    port.section = "Sharing";
    port.type = SettingInfo::Type::Number;
    port.defaultValue = "4304";
    port.min = 1;
    port.max = 65535;
    port.description = "Without a tunnel: the port share serves on, on "
                       "localhost.";
    port.global = true;
    port.hostOnly = true;
    port.set = [](ProjectSettings &settings, const std::string &value) {
        settings.sharePort = 0;
        if (value.empty()) {
            return std::string{};
        }
        auto number = parseNumber(value, 1, 65535);
        if (!number) {
            return std::string{"share_port is not a port (1 to 65535)"};
        }
        settings.sharePort = *number;
        return std::string{};
    };
    ret.push_back(std::move(port));

    auto approval = SettingInfo{};
    approval.key = "share_approval";
    approval.section = "Sharing";
    approval.type = SettingInfo::Type::Choice;
    approval.defaultValue = "host";
    approval.choices = {"host", "anyone", "none"};
    approval.description = "Who lets a new person into a shared session: "
                           "who started sharing, anyone already in, or "
                           "nobody asked.";
    approval.global = true;
    approval.hostOnly = true;
    approval.set = [](ProjectSettings &settings, const std::string &value) {
        settings.shareApproval = value;
        return std::string{};
    };
    ret.push_back(std::move(approval));

    auto outside = SettingInfo{};
    outside.key = "share_outside_project";
    outside.section = "Sharing";
    outside.type = SettingInfo::Type::Choice;
    outside.defaultValue = "off";
    outside.choices = {"off", "on"};
    outside.description = "Whether guests of a shared session may open, "
                          "save or rename files outside the project.";
    outside.global = true;
    outside.hostOnly = true;
    outside.set = [](ProjectSettings &settings, const std::string &value) {
        settings.shareOutsideProject = value;
        return std::string{};
    };
    ret.push_back(std::move(outside));

    return ret;
}

} // namespace

const std::vector<SettingInfo> &settingsSchema() {
    static const auto schema = createSchema();
    return schema;
}

std::optional<std::string> settingValue(const Json &json,
                                        const SettingInfo &setting) {
    const auto *node = &json;
    for (auto &name : split(setting.key)) {
        if (node->type != Json::Object) {
            return std::nullopt;
        }
        auto it = node->find(name);
        if (it == node->end()) {
            return std::nullopt;
        }
        node = &*it;
    }
    if (node->type == Json::Object || node->type == Json::Array ||
        node->type == Json::Null || node->type == Json::None) {
        return std::nullopt;
    }
    return node->value;
}

void setSettingValue(Json &json,
                     const SettingInfo &setting,
                     const std::optional<std::string> &value) {
    const auto names = split(setting.key);
    auto *node = &json;
    for (size_t i = 0; i + 1 < names.size(); ++i) {
        auto it = node->find(names.at(i));
        if (it == node->end()) {
            if (!value) {
                return; // Nothing to remove.
            }
            node = &(*node)[names.at(i)];
            node->type = Json::Object;
        }
        else {
            node = &*it;
        }
    }
    const auto &name = names.back();
    if (!value || value->empty()) {
        if (node->find(name) != node->end()) {
            node->remove(name);
        }
        return;
    }
    // Through the child: assigning a Json to it would also replace its name.
    auto &child = (*node)[name];
    if (setting.type == SettingInfo::Type::Number) {
        if (auto number = parseNumber(*value, setting.min, setting.max)) {
            child.number(*number);
            return;
        }
    }
    child.string(*value);
}

std::string writeSetting(const std::string &path,
                         const SettingInfo &setting,
                         const std::optional<std::string> &value) {
    auto json = Json{Json::Object};
    if (std::filesystem::exists(path)) {
        auto file = std::ifstream{path};
        if (!file) {
            return "Could not read " + path;
        }
        try {
            json.parse(file);
        }
        catch (std::exception &error) {
            // Not written: it would lose what could not be read.
            return path + " could not be read: " + error.what();
        }
        if (json.type != Json::Object) {
            return path + " is not a JSON object";
        }
    }
    setSettingValue(json, setting, value);

    if (auto parent = std::filesystem::path{path}.parent_path();
        !parent.empty() && !std::filesystem::exists(parent)) {
        auto error = std::error_code{};
        std::filesystem::create_directories(parent, error);
        if (error) {
            return "Could not create " + parent.string();
        }
    }

    // Through a new file, so that a failed write leaves the old one.
    const auto temporary = path + ".tmp";
    {
        auto file = std::ofstream{temporary};
        file << json.stringify(4) << "\n";
        if (!file) {
            return "Could not write " + temporary;
        }
    }
    auto error = std::error_code{};
    std::filesystem::rename(temporary, path, error);
    if (error) {
        return "Could not write " + path + ": " + error.message();
    }
    return {};
}
