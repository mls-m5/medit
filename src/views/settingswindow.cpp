#include "views/settingswindow.h"
#include "files/config.h"
#include "files/project.h"
#include "files/projectsettings.h"
#include "script/ienvironment.h"
#include "syntax/palette.h"
#include "views/controls/controls.h"
#include "views/mainwindow.h"
#include "views/popup.h"
#include <array>
#include <cstdlib>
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

/// The settings file at `path`, or an empty object if it does not exist or
/// cannot be read (then `error` says why).
Json readSettings(const std::filesystem::path &path, std::string &error) {
    auto json = Json{Json::Object};
    if (path.empty() || !std::filesystem::exists(path)) {
        return json;
    }
    try {
        auto file = std::ifstream{path};
        json.parse(file);
    }
    catch (std::exception &e) {
        error = path.string() + " could not be read: " + e.what();
        return Json{Json::Object};
    }
    return json;
}

/// `path` from the home directory as "~/...", or as it is.
std::string shortPath(const std::filesystem::path &path) {
    if (auto home = getenv("HOME"); home && *home) {
        auto relative = path.lexically_relative(home);
        if (!relative.empty() && *relative.begin() != "..") {
            return "~/" + relative.string();
        }
    }
    return path.string();
}

} // namespace

SettingsForm::SettingsForm(SettingsScope scope,
                           std::filesystem::path projectPath,
                           std::filesystem::path globalPath)
    : _scope{scope}
    , _projectPath{std::move(projectPath)}
    , _globalPath{std::move(globalPath)} {
    help(FString{scope == SettingsScope::Project
                     ? "↑↓ move  ←→ change  Enter edit  d default  "
                       "Tab global  Esc close"
                     : "↑↓ move  ←→ change  Enter edit  d default  "
                       "Tab project  Esc close",
                 Palette::comment});
    auto section = std::string{};
    for (auto &setting : settingsSchema()) {
        if (scope == SettingsScope::Global && !setting.global) {
            continue; // Belongs to a project.
        }
        if (setting.section != section) {
            section = setting.section;
            this->section(FString{section});
        }
        auto control = createControl(setting);
        auto row =
            add(FString{setting.key}, control, FString{setting.description});
        _settings.push_back({&setting, row, control});
    }
    readFiles();
    for (size_t i = 0; i < _settings.size(); ++i) {
        _settings.at(i).control->onChange([this, i] {
            if (!_showing) {
                auto &row = _settings.at(i);
                write(row, controlValue(row));
            }
        });
    }
}

void SettingsForm::readFiles() {
    auto error = std::string{};
    const auto project = readSettings(_projectPath, error);
    const auto global = readSettings(_globalPath, error);
    if (!error.empty()) {
        status(error);
    }
    const auto &own = _scope == SettingsScope::Project ? project : global;
    const auto &other = _scope == SettingsScope::Project ? global : project;
    for (auto &row : _settings) {
        show(row,
             settingValue(own, *row.setting),
             row.setting->global ? settingValue(other, *row.setting)
                                 : std::nullopt);
    }
}

void SettingsForm::show(SettingRow &row,
                        const std::optional<std::string> &own,
                        const std::optional<std::string> &other) {
    _showing = true;
    const auto &setting = *row.setting;
    // A project without its own value has the global one; the global
    // settings show their own value, or the default.
    auto inherited = _scope == SettingsScope::Project ? other : std::nullopt;
    const auto value = own ? own : inherited;
    const auto shown = value.value_or(setting.defaultValue);

    auto *control = row.control.get();
    if (auto number = dynamic_cast<NumberField *>(control)) {
        number->value(shown.empty() ? std::to_string(setting.min) : shown);
    }
    else if (auto choice = dynamic_cast<Choice *>(control)) {
        choice->value(shown);
    }
    else if (auto text = dynamic_cast<TextField *>(control)) {
        text->value(value.value_or(""));
    }

    auto note = std::string{};
    if (_scope == SettingsScope::Project) {
        note = own ? "project" : inherited ? "global" : "default";
    }
    else {
        note = own ? "global" : "default";
        if (other) {
            note += "  (project: " + *other + ")";
        }
    }
    this->note(row.row, FString{note});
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
    if (path().empty()) {
        status("No home directory for the global settings");
        readFiles();
        return;
    }
    auto error = writeSetting(path().string(), *row.setting, value);
    if (!error.empty()) {
        status(error);
        readFiles(); // Show what the files have.
        return;
    }
    readFiles();
    const auto isSet = value && !value->empty();
    status(row.setting->key + (isSet ? " = " + *value : " reset") + " in " +
           shortPath(path()));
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
    if (key.key == Key::Tab && !key.hasModifiers()) {
        if (_switch) {
            _switch();
        }
        return true;
    }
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
    auto projectPath = project.settings().settingsPath;
    if (projectPath.empty()) {
        if (project.settings().root.empty()) {
            env->statusMessage(FString{"No project to show the settings of"});
            return;
        }
        projectPath =
            project.settings().root / ProjectSettings::projectFileName;
    }
    const auto globalPath = globalSettingsPath();

    auto projectTitle = projectPath.string();
    const auto &root = project.settings().root;
    if (!root.empty()) {
        auto relative = projectPath.lexically_relative(root);
        if (!relative.empty() && *relative.begin() != "..") {
            projectTitle = relative.string();
        }
    }

    auto forms = std::array{
        std::make_shared<SettingsForm>(
            SettingsScope::Project, projectPath, globalPath),
        std::make_shared<SettingsForm>(
            SettingsScope::Global, projectPath, globalPath),
    };
    const auto titles = std::array{
        FString{"Project settings: " + projectTitle},
        FString{"Global settings: " + shortPath(globalPath)},
    };

    auto popup =
        std::make_shared<Popup>(&env->mainWindow(), FString{titles.at(0)});
    auto weakPopup = std::weak_ptr{popup};
    auto weak = std::weak_ptr{env};
    for (size_t i = 0; i < forms.size(); ++i) {
        auto &form = forms.at(i);
        form->onStatus([weak](std::string text) {
            if (auto env = weak.lock()) {
                env->statusMessage(FString{text});
            }
        });
        form->onWritten([weak] {
            // The global file and a settings file outside the project are
            // not watched.
            if (auto env = weak.lock()) {
                env->project().refresh();
            }
        });
        // Each form holds the other for Tab; the popup's onClose below
        // breaks that cycle.
        form->onSwitch(
            [weakPopup, next = forms.at(1 - i), title = titles.at(1 - i)] {
                auto popup = weakPopup.lock();
                if (!popup) {
                    return;
                }
                next->readFiles(); // The other form may have written one.
                popup->title(title);
                popup->content(next);
                popup->maxSize(100, next->rows() + 2 + 3);
                if (auto *window =
                        dynamic_cast<MainWindow *>(popup->window())) {
                    window->placePopup();
                }
            });
    }
    popup->onClose([forms] {
        for (auto &form : forms) {
            form->onSwitch({});
        }
    });
    popup->content(forms.at(0));
    // The rows, the frame and the lines below them; not wider than needed.
    popup->maxSize(100, forms.at(0)->rows() + 2 + 3);
    env->mainWindow().showPopup(popup);
}
