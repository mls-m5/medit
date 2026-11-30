#include "views/settingswindow.h"
#include "files/config.h"
#include "files/project.h"
#include "files/projectsettings.h"
#include "script/commandvariables.h"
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
                           std::filesystem::path globalPath,
                           std::string configuration)
    : _scope{scope}
    , _projectPath{std::move(projectPath)}
    , _globalPath{std::move(globalPath)}
    , _configuration{std::move(configuration)} {
    help(FString{"↑↓ move  ←→ change  Enter edit  d default  Tab next  "
                 "Esc close",
                 Palette::comment});
    auto section = std::string{};
    for (auto &setting : settingsSchema()) {
        if (scope == SettingsScope::Global && !setting.global) {
            continue; // Belongs to a project.
        }
        if (scope != SettingsScope::Global && setting.hostOnly) {
            continue; // Only in the global settings.
        }
        if (scope == SettingsScope::Configuration &&
            !setting.perConfiguration) {
            continue; // The same in every configuration.
        }
        const auto *written = &setting;
        if (scope == SettingsScope::Configuration) {
            auto copy = setting;
            copy.key = "configurations." + _configuration + "." + setting.key;
            _configurationSettings.push_back(std::move(copy));
            written = &_configurationSettings.back();
        }
        if (setting.section != section) {
            section = setting.section;
            this->section(FString{section});
        }
        auto control = createControl(setting);
        auto row =
            add(FString{setting.key}, control, FString{setting.description});
        _settings.push_back({written, &setting, row, control});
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
    for (auto &row : _settings) {
        const auto &base = *row.base;
        const auto projectValue = settingValue(project, base);
        const auto globalValue =
            base.global ? settingValue(global, base) : std::nullopt;
        switch (_scope) {
        case SettingsScope::Project:
            show(row, projectValue, globalValue, "global", "");
            break;
        case SettingsScope::Global:
            show(row,
                 globalValue,
                 std::nullopt,
                 "",
                 projectValue ? "(project: " + *projectValue + ")" : "");
            break;
        case SettingsScope::Configuration:
            show(row,
                 settingValue(project, *row.setting),
                 projectValue ? projectValue : globalValue,
                 projectValue ? "project" : "global",
                 "");
            break;
        }
    }
}

void SettingsForm::show(SettingRow &row,
                        const std::optional<std::string> &own,
                        const std::optional<std::string> &inherited,
                        const std::string &from,
                        const std::string &extra) {
    _showing = true;
    const auto &setting = *row.base;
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

    auto note =
        std::string{own         ? (_scope == SettingsScope::Project  ? "project"
                                   : _scope == SettingsScope::Global ? "global"
                                                                     : "configuration")
                    : inherited ? from
                                : "default"};
    if (!extra.empty()) {
        note += "  " + extra;
    }
    this->note(row.row, FString{note});
    // What a command or path with variables runs as, on the description
    // line, which has room for a long path.
    auto description = FString{setting.description};
    if (_expand && value && value->find("${") != std::string::npos) {
        auto error = std::string{};
        auto expanded = _expand(*value, error);
        description = error.empty() ? FString{"→ " + expanded, Palette::string}
                                    : FString{error, Palette::error};
        description += FString{"   " + setting.description};
    }
    this->description(row.row, std::move(description));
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
    if (_readOnly) {
        status("The global settings are the host's; a guest can't change "
               "them");
        readFiles();
        return;
    }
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

    const auto &configuration = project.settings().configuration;
    auto forms = std::array{
        std::make_shared<SettingsForm>(
            SettingsScope::Project, projectPath, globalPath),
        std::make_shared<SettingsForm>(
            SettingsScope::Global, projectPath, globalPath),
        std::make_shared<SettingsForm>(SettingsScope::Configuration,
                                       projectPath,
                                       globalPath,
                                       configuration),
    };
    const auto titles = std::array{
        FString{"Project settings: " + projectTitle},
        FString{"Global settings: " + shortPath(globalPath)},
        FString{"Configuration: " + configuration + " in " + projectTitle},
    };
    // A guest's: the host's global settings only shown
    if (env->mainWindow().isSharedSessionGuest()) {
        forms.at(1)->readOnly(true);
    }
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
        // Each form holds the next for Tab; the popup's onClose below
        // breaks that cycle.
        form->onExpand([weak](const std::string &text, std::string &error) {
            auto env = weak.lock();
            if (!env) {
                return text;
            }
            const auto vars = commandVariables(*env);
            auto unknown = vars.unknownNames(text);
            auto ret = vars.expand(text, error);
            if (error.empty() && !unknown.empty()) {
                error = "unknown: ${" + unknown.front() + "}";
            }
            return ret;
        });
        const auto next = (i + 1) % forms.size();
        form->onSwitch(
            [weakPopup, next = forms.at(next), title = titles.at(next)] {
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
