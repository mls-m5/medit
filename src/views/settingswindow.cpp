#include "views/settingswindow.h"
#include "files/project.h"
#include "files/projectsettings.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "views/controls/controls.h"
#include "views/mainwindow.h"
#include "views/popup.h"
#include <fstream>
#include <json/json.h>

namespace {

std::shared_ptr<Control> createControl(const SettingInfo &setting) {
    switch (setting.type) {
    case SettingInfo::Type::Number:
        return std::make_shared<NumberField>(
            setting.min, setting.min, setting.max);
    case SettingInfo::Type::Choice:
        return std::make_shared<Choice>(setting.choices);
    case SettingInfo::Type::Text:
        break;
    }
    return std::make_shared<TextField>();
}

} // namespace

SettingsForm::SettingsForm(std::filesystem::path path)
    : _path{std::move(path)} {
    help(FString{"↑↓ move  ←→ change  Enter edit  d default  Esc close",
                 Palette::comment});
    auto section = std::string{};
    for (auto &setting : settingsSchema()) {
        if (setting.section != section) {
            section = setting.section;
            this->section(FString{section});
        }
        auto control = createControl(setting);
        auto row =
            add(FString{setting.key}, control, FString{setting.description});
        _settings.push_back({&setting, row, control});
    }
    readFile();
    for (size_t i = 0; i < _settings.size(); ++i) {
        _settings.at(i).control->onChange([this, i] {
            if (!_showing) {
                auto &row = _settings.at(i);
                write(row, controlValue(row));
            }
        });
    }
}

void SettingsForm::readFile() {
    auto json = Json{Json::Object};
    if (std::filesystem::exists(_path)) {
        try {
            auto file = std::ifstream{_path};
            json.parse(file);
        }
        catch (std::exception &error) {
            status(_path.string() + " could not be read: " + error.what());
        }
    }
    for (auto &row : _settings) {
        show(row, settingValue(json, *row.setting));
    }
}

void SettingsForm::show(SettingRow &row,
                        const std::optional<std::string> &value) {
    _showing = true;
    row.isSet = value.has_value();
    const auto shown = value.value_or(row.setting->defaultValue);
    auto *control = row.control.get();
    if (auto number = dynamic_cast<NumberField *>(control)) {
        number->value(shown.empty() ? std::to_string(row.setting->min) : shown);
    }
    else if (auto choice = dynamic_cast<Choice *>(control)) {
        choice->value(shown);
    }
    else if (auto text = dynamic_cast<TextField *>(control)) {
        text->value(value.value_or(""));
    }
    note(row.row, FString{row.isSet ? "project" : "default"});
    _showing = false;
}

std::string SettingsForm::controlValue(const SettingRow &row) const {
    auto *control = row.control.get();
    if (auto text = dynamic_cast<TextField *>(control)) {
        return text->value(); // Also a NumberField.
    }
    if (auto choice = dynamic_cast<Choice *>(control)) {
        return choice->value();
    }
    return {};
}

void SettingsForm::write(SettingRow &row,
                         const std::optional<std::string> &value) {
    auto error = writeSetting(_path.string(), *row.setting, value);
    if (!error.empty()) {
        status(error);
        readFile(); // Show what the file has.
        return;
    }
    const auto isSet = value && !value->empty();
    if (isSet) {
        row.isSet = true;
        note(row.row, FString{"project"});
    }
    else {
        show(row, std::nullopt);
    }
    status(row.setting->key + (isSet ? " = " + *value : " reset") + " in " +
           _path.filename().string());
    if (_written) {
        _written();
    }
}

void SettingsForm::status(std::string text) {
    if (_status) {
        _status(std::move(text));
    }
}

bool SettingsForm::keyPress(std::shared_ptr<IEnvironment> env) {
    if (Form::keyPress(env)) {
        return true;
    }
    const auto key = env->key();
    if (key.key == Key::Text && !key.hasModifiers() && key.symbol == 'd') {
        for (auto &row : _settings) {
            if (row.row == current()) {
                write(row, std::nullopt);
            }
        }
        return true;
    }
    return false;
}

void showSettings(std::shared_ptr<IEnvironment> env) {
    auto &project = env->project();
    auto path = project.settings().settingsPath;
    if (path.empty()) {
        if (project.settings().root.empty()) {
            env->statusMessage(FString{"No project to show the settings of"});
            return;
        }
        path = project.settings().root / ProjectSettings::projectFileName;
    }
    auto form = std::make_shared<SettingsForm>(path);
    auto weak = std::weak_ptr{env};
    form->onStatus([weak](std::string text) {
        if (auto env = weak.lock()) {
            env->statusMessage(FString{text});
        }
    });
    form->onWritten([weak] {
        // Also when the file is outside the watched project directory.
        if (auto env = weak.lock()) {
            env->project().refresh();
        }
    });
    auto title = path.string();
    const auto &root = project.settings().root;
    if (!root.empty()) {
        auto relative = path.lexically_relative(root);
        if (!relative.empty() && *relative.begin() != "..") {
            title = relative.string();
        }
    }
    auto popup = std::make_shared<Popup>(&env->mainWindow(),
                                         FString{"Settings: " + title});
    popup->content(form);
    // The rows, the frame and the lines below them; not wider than needed.
    popup->maxSize(100, form->rows() + 2 + 3);
    env->mainWindow().showPopup(popup);
}
