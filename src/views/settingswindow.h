#pragma once

#include "files/settingsschema.h"
#include "views/controls/form.h"
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/// Which settings file a settings form writes.
enum class SettingsScope {
    Project, ///< The project's .medit.json: every setting
    Global,  ///< ~/.config/medit/settings.json: the settings for every project
    /// The current configuration in the project's "configurations": the
    /// settings that may differ between configurations
    Configuration,
};

/// The settings (see settingsSchema) of one scope as a form. A change is
/// written to its file at once, keeping the rest of the file; `d` resets the
/// selected setting, so that the global setting or the default applies, and
/// Tab asks to show the other scope (see onSwitch).
///
/// The note after each value says where it comes from: "configuration",
/// "project", "global" or "default"; in the global settings also a project's
/// own value, which goes before them. A command or path with variables also
/// shows what it expands to (see onExpand).
class SettingsForm : public Form {
public:
    /// `configuration` is the configuration a Configuration form shows.
    SettingsForm(SettingsScope scope,
                 std::filesystem::path projectPath,
                 std::filesystem::path globalPath,
                 std::string configuration = "default");

    SettingsScope scope() const {
        return _scope;
    }
    /// The file this form writes.
    const std::filesystem::path &path() const {
        return _scope == SettingsScope::Global ? _globalPath : _projectPath;
    }

    /// Reads both files again, e.g. after the other form wrote one.
    void readFiles();

    /// Called with what to show in the status line, e.g. a write error.
    void onStatus(std::function<void(std::string)> f) {
        _status = std::move(f);
    }
    /// Called after the file is written.
    void onWritten(std::function<void()> f) {
        _written = std::move(f);
    }
    /// Called on Tab, to show the next scope.
    void onSwitch(std::function<void()> f) {
        _switch = std::move(f);
    }
    /// Expands a value with variables, for the note; sets the error, e.g.
    /// "unknown ${X}". Without it values are shown as written.
    void onExpand(
        std::function<std::string(const std::string &, std::string &)> f) {
        _expand = std::move(f);
        readFiles();
    }

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

    /// Shown but not changed: a guest of a shared session and the host's
    /// global settings
    void readOnly(bool value) {
        _readOnly = value;
    }

private:
    bool _readOnly = false;
    struct SettingRow {
        const SettingInfo *setting; ///< The key in the file this form writes
        const SettingInfo *base;    ///< As in the schema
        size_t row;
        std::shared_ptr<Control> control;
    };

    /// Shows `own`, else `inherited` (from `from`); `extra` goes after the
    /// note.
    void show(SettingRow &row,
              const std::optional<std::string> &own,
              const std::optional<std::string> &inherited,
              const std::string &from,
              const std::string &extra);
    void write(SettingRow &row, const std::optional<std::string> &value);
    std::string controlValue(const SettingRow &row) const;
    void status(std::string text);

    SettingsScope _scope;
    std::filesystem::path _projectPath;
    std::filesystem::path _globalPath;
    std::string _configuration;
    /// For a Configuration form: the settings with their keys below
    /// "configurations.NAME". A deque, since the rows point into it.
    std::deque<SettingInfo> _configurationSettings;
    std::vector<SettingRow> _settings;
    std::function<std::string(const std::string &, std::string &)> _expand;
    std::function<void(std::string)> _status;
    std::function<void()> _written;
    std::function<void()> _switch;
    bool _showing = false; // Setting the controls, not the user
};

/// Shows the project's settings in a popup; Tab switches to the global ones,
/// and then to the current configuration's.
void showSettings(std::shared_ptr<IEnvironment> env);
