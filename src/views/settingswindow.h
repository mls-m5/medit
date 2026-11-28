#pragma once

#include "files/settingsschema.h"
#include "views/controls/form.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

/// The project's settings (see settingsSchema) as a form. A change is written
/// to the settings file at once, keeping the rest of the file; `d` resets the
/// selected setting to its default.
class SettingsForm : public Form {
public:
    explicit SettingsForm(std::filesystem::path path);

    /// Called with what to show in the status line, e.g. a write error.
    void onStatus(std::function<void(std::string)> f) {
        _status = std::move(f);
    }
    /// Called after the file is written.
    void onWritten(std::function<void()> f) {
        _written = std::move(f);
    }

    const std::filesystem::path &path() const {
        return _path;
    }

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

private:
    struct SettingRow {
        const SettingInfo *setting;
        size_t row;
        std::shared_ptr<Control> control;
        bool isSet = false;
    };

    void readFile();
    void show(SettingRow &row, const std::optional<std::string> &value);
    void write(SettingRow &row, const std::optional<std::string> &value);
    std::string controlValue(const SettingRow &row) const;
    void status(std::string text);

    std::filesystem::path _path;
    std::vector<SettingRow> _settings;
    std::function<void(std::string)> _status;
    std::function<void()> _written;
    bool _showing = false; // Setting the controls, not the user
};

/// Shows the project's settings in a popup.
void showSettings(std::shared_ptr<IEnvironment> env);
