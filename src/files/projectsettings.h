#pragma once

#include "files/variables.h"
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ProjectSettings {
    std::filesystem::path root;
    std::filesystem::path settingsPath;
    /// The commands, as written: they may hold ${NAME} (see Variables).
    std::string configureCommand; ///< "configure"
    std::string buildCommand;     ///< "build"
    std::string testCommand;      ///< "test"
    std::string runCommand;       ///< "run"

    /// The settable variables (see vars()), as written; empty for the
    /// default.
    std::string sourceDir;  ///< "source_dir": SOURCE_DIR
    std::string buildDir;   ///< "build_dir": BUILD_DIR
    std::string buildType;  ///< "build_type": BUILD_TYPE
    std::string workingDir; ///< "working_dir": WORKING_DIR
    /// "build_jobs": JOBS, the build's parallel jobs; 0 for the default,
    /// the number of hardware threads (see defaultJobs()).
    size_t buildJobs = 0;
    /// "variables": the project's own variables.
    std::map<std::string, std::string> userVariables;

    /// The current configuration (see docs/build-configurations-design.md),
    /// chosen per user (see storedState), and every configuration's name:
    /// those in "configurations", then the CMake configure presets, then
    /// the build directories build/NAME with a CMakeCache.txt; "default" if
    /// there are none.
    std::string configuration = "default";
    std::vector<std::string> configurations = {"default"};
    /// The current configuration is a CMake configure preset (in
    /// CMakePresets.json or CMakeUserPresets.json in the root).
    bool presetConfiguration = false;
    std::vector<std::string> flags;
    std::string formatCommand;

    struct DebugInfo {
        std::string command;
        std::filesystem::path workingDir;

        bool operator==(const DebugInfo &) const = default;
    };

    DebugInfo debug;

    // Editor settings. Unset (0 or empty) means: medit's global settings
    // (not implemented yet), else the default.
    /// "tab_width": columns between tab stops.
    size_t tabWidth = 0;
    /// "vertical_movement": "column" (j/k keep the screen column, as in vim)
    /// or "character" (they keep the character's index on the line).
    std::string verticalMovement;
    /// "ctrl_keys": "medit" (Ctrl+key runs medit's shortcut before vim's
    /// command for it) or "vim".
    std::string ctrlKeys;
    /// "autosave": "on" (or unset, the default) saves changed files a while
    /// after the last edit (autosave_delay seconds); "off" does not.
    std::string autosave;
    /// "signs": "unicode" (the default) or "ascii": how the annotations in
    /// the sign column are drawn.
    std::string signs;
    /// "wheel_lines": lines a step of the mouse wheel scrolls; 0 for the
    /// default (3).
    size_t wheelLines = 0;
    /// "project_files": "git" (or unset, the default) for the files Git knows
    /// about and new ones it does not ignore, all files without Git; "all"
    /// for every file in the directory, ignored ones too. What the tree,
    /// Ctrl+O and find in project see.
    std::string projectFiles;
    /// "auto_close_brace": "on" (or unset, the default) adds the } a { lacks
    /// on Enter after it; "off" does not.
    std::string autoCloseBrace;
    /// "keymap": "vim" (or unset, the default) or "human": vim's modes, or
    /// typing as in an ordinary editor (see createHumanMode).
    std::string keymap;
    /// "git_blame": "on" shows who changed the cursor's line in the status
    /// line where there is room; "off" (or unset, the default) does not.
    std::string gitBlame;
    /// "column_limit": where the text area is shaded and long lines wrap;
    /// 0 for none, unset for the default (80).
    std::optional<size_t> columnLimit;
    /// "autosave_delay": seconds; 0 for the default.
    size_t autosaveDelay = 0;

    /// Sharing a session (share; docs/collaboration-design.md), global:
    /// "share_ssh_host": ssh's destination for the tunnel; empty: none, and
    /// the session is served on localhost:share_port.
    std::string shareSshHost;
    /// "share_remote_socket": the tunnel's socket on that host
    std::string shareRemoteSocket;
    /// "share_url": the address to give others (the token is added)
    std::string shareUrl;
    /// "share_port": without a tunnel; 0 for the default (4304)
    size_t sharePort = 0;
    /// "share_approval": "host" (unset, the default), "anyone" or "none"
    std::string shareApproval;
    /// "web_root": the browser client's files (build/emscripten/client)
    std::string webRoot;
    /// "share_outside_project": "on" lets guests open files outside the
    /// project; "off" (unset, the default) does not
    std::string shareOutsideProject;
    /// "share_allowed_paths": more folders guests may reach, ':' between
    std::string shareAllowedPaths;

    bool operator==(const ProjectSettings &) const = default;

    bool load(std::filesystem::path path);

    /// The built-in variables (PROJECT_DIR, SOURCE_DIR, CONFIGURATION,
    /// BUILD_DIR, BUILD_TYPE, WORKING_DIR, JOBS) and the project's own. The
    /// directories are absolute. FILE and the target's variables are added
    /// by the caller.
    Variables vars() const;

    /// The hardware threads, at least 1: the default of build_jobs.
    static size_t defaultJobs();

    /// The names medit sets itself; "variables" cannot use them.
    static const std::vector<std::string> &builtInVariables();

    /// Where `run` starts: ${WORKING_DIR} if `run` is not set or
    /// `working_dir` is, else the root (as before variables, for a `run`
    /// that changes directory itself). See workingDirectory().
    std::filesystem::path runDirectory(const Variables &vars,
                                       std::string &error) const;

    /// debug.working_dir, expanded and relative to the root, else
    /// ${WORKING_DIR} (see workingDirectory()).
    std::filesystem::path debugWorkingDirectory(const Variables &vars,
                                                std::string &error) const;

    /// ${WORKING_DIR}. Created if it is missing and set (working_dir); the
    /// default (the build directory) is used only if it exists, else the
    /// root. Empty on an error; then `error` says why.
    std::filesystem::path workingDirectory(const Variables &vars,
                                           std::string &error) const;
    void save();

    /// A value medit keeps for this user and this project (not in
    /// .medit.json, which is shared): "configuration", "target". Empty if
    /// not stored.
    static std::string storedState(const std::filesystem::path &root,
                                   const std::string &key);
    /// Stores a value for storedState(), or removes it if `value` is empty.
    /// @return An error message, or empty.
    static std::string storeState(const std::filesystem::path &root,
                                  const std::string &key,
                                  const std::string &value);

    static std::filesystem::path findProject(std::filesystem::path fileInPath,
                                             bool createIfDoesNotExist);

    static std::vector<ProjectSettings> fetchRecentProjects();
    static void makeProjectAvailable(std::filesystem::path settingsPath);

    /// The commands for a CMake project that sets none of its own.
    static constexpr std::string_view cmakeConfigure =
        "cmake -S \"${SOURCE_DIR}\" -B \"${BUILD_DIR}\" "
        "-DCMAKE_BUILD_TYPE=${BUILD_TYPE} -DCMAKE_EXPORT_COMPILE_COMMANDS=ON";
    /// The configure command for a configuration that is a CMake preset.
    static constexpr std::string_view cmakePresetConfigure =
        "cmake --preset \"${CONFIGURATION}\"";
    static constexpr std::string_view cmakeBuild =
        "cmake --build \"${BUILD_DIR}\" -j ${JOBS}";
    static constexpr std::string_view cmakeTest =
        "ctest --test-dir \"${BUILD_DIR}\" --output-on-failure";

    static inline const std::string_view projectFileName = ".medit.json";
    // When the project files are named
    static inline const std::string_view projectExtension = ".medit";

    static std::filesystem::path findRoot(std::filesystem::path);

    static std::filesystem::path createAnonymousProject(
        std::filesystem::path root);
};
