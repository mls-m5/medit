#pragma once

#include "files/settingsschema.h"
#include "views/controls/form.h"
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
};

/// The settings (see settingsSchema) of one scope as a form. A change is
/// written to its file at once, keeping the rest of the file; `d` resets the
/// selected setting, so that the global setting or the default applies, and
/// Tab asks to show the other scope (see onSwitch).
///
/// The note after each value says where it comes from: "project", "global"
/// or "default"; in the global settings also a project's own value, which
/// goes before them.
class SettingsForm : public Form {
public:
    SettingsForm(SettingsScope scope,
                 std::filesystem::path projectPath,
                 std::filesystem::path globalPath);

    SettingsScope scope() const {
        return _scope;
    }
    /// The file this form writes.
    const std::filesystem::path &path() const {
        return _scope == SettingsScope::Project ? _projectPath : _globalPath;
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
    /// Called on Tab, to show the other scope.
    void onSwitch(std::function<void()> f) {
        _switch = std::move(f);
    }

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

private:
    struct SettingRow {
        const SettingInfo *setting;
        size_t row;
        std::shared_ptr<Control> control;
    };

    void show(SettingRow &row,
              const std::optional<std::string> &own,
              const std::optional<std::string> &other);
    void write(SettingRow &row, const std::optional<std::string> &value);
    std::string controlValue(const SettingRow &row) const;
    void status(std::string text);

    SettingsScope _scope;
    std::filesystem::path _projectPath;
    std::filesystem::path _globalPath;
    std::vector<SettingRow> _settings;
    std::function<void(std::string)> _status;
    std::function<void()> _written;
    std::function<void()> _switch;
    bool _showing = false; // Setting the controls, not the user
};

/// Shows the project's settings in a popup; Tab switches to the global ones.
void showSettings(std::shared_ptr<IEnvironment> env);
