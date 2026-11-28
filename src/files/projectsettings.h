#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

struct ProjectSettings {
    std::filesystem::path root;
    std::filesystem::path settingsPath;
    std::string buildCommand;
    std::string runCommand;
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

    bool operator==(const ProjectSettings &) const = default;

    bool load(std::filesystem::path path);

    /// debug.working_dir from the project's root, created if it does not
    /// exist (e.g. build/default in a new checkout). Empty if it is not set,
    /// or could not be created; then `error` says why.
    std::filesystem::path debugWorkingDirectory(std::string &error) const;
    void save();

    static std::filesystem::path findProject(std::filesystem::path fileInPath,
                                             bool createIfDoesNotExist);

    static std::vector<ProjectSettings> fetchRecentProjects();
    static void makeProjectAvailable(std::filesystem::path settingsPath);

    static inline const std::string_view projectFileName = ".medit.json";
    // When the project files are named
    static inline const std::string_view projectExtension = ".medit";

    static std::filesystem::path findRoot(std::filesystem::path);

    static std::filesystem::path createAnonymousProject(
        std::filesystem::path root);
};
