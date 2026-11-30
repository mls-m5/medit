#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Json;
struct ProjectSettings;

/// One setting in .medit.json: everything both reading the file and the
/// settings editor need, so that a setting is added in one place.
struct SettingInfo {
    enum class Type {
        Number, ///< A whole number from `min` to `max`
        Choice, ///< One of `choices`
        Text,
    };

    /// The key, with "." between levels: "tab_width", "debug.command".
    std::string key;
    /// The heading it is shown under.
    std::string section;
    Type type = Type::Text;
    /// The value when it is not set, as text; empty for none.
    std::string defaultValue;
    std::vector<std::string> choices;
    size_t min = 0;
    size_t max = 0;
    std::string description;
    /// Can also be set for every project, in the global settings.
    bool global = false;
    /// Can differ between the project's configurations ("configurations").
    bool perConfiguration = false;
    /// The host's (who runs medit): read from the global settings only,
    /// never from a project's file, which the guests of a shared session
    /// can edit. For the settings that decide what guests may do.
    bool hostOnly = false;

    /// Sets the setting in `settings` from its text, or to unset if empty.
    /// @return An error for a value it does not accept (which leaves the
    /// setting unset), or empty.
    std::function<std::string(ProjectSettings &, const std::string &)> set;
};

/// Every setting the editor knows, in the order they are shown.
const std::vector<SettingInfo> &settingsSchema();

/// The setting's value in `json` (a whole .medit.json) as text, or nothing
/// if it is not set.
std::optional<std::string> settingValue(const Json &json,
                                        const SettingInfo &setting);

/// Sets `setting` in `json` to `value` (numbers as numbers), or removes it if
/// `value` is empty. Other keys are kept as they are.
void setSettingValue(Json &json,
                     const SettingInfo &setting,
                     const std::optional<std::string> &value);

/// Writes `setting` to the settings file at `path`, keeping the rest of the
/// file, and creates the file if it does not exist.
/// @return An error message, or empty.
std::string writeSetting(const std::string &path,
                         const SettingInfo &setting,
                         const std::optional<std::string> &value);
