#include "saveinteraction.h"
#include "core/coreenvironment.h"
#include "files/diskcheck.h"
#include "files/project.h"
#include "interaction.h"
#include "script/ienvironment.h"
#include "script/simpleinteraction.h"
#include "syntax/palette.h"
#include "views/mainwindow.h"
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace {

void handleUserFileNameResponse(std::shared_ptr<IEnvironment> env,
                                const Interaction &i,
                                std::shared_ptr<Buffer> buffer) {
    auto si = SimpleInteraction{};

    si.deserialize(i.text);

    auto path = si.at("file");
    if (!env->mainWindow().mayUse(std::string{path}, "save")) {
        return;
    }

    if (path.empty()) {
        return;
    }

    if (si.at("overwrite") != "yes" && std::filesystem::exists(path)) {
        auto si = SimpleInteraction{
            "File exists, submit again if you want to save to this file?",
            {
                {"file", std::string{path}},
                {"overwrite", "yes"},
            }};

        auto ni = Interaction{si.serialize(), {100000, 1}};

        env->mainWindow().interactions().newInteraction(
            ni, [buffer](auto &&a, auto &&b) {
                handleUserFileNameResponse(a, b, buffer);
            });
        return;
    }

    try {
        if (!env->core().files().save(*buffer, path, &env->fileSystem())) {
            // Just use single handling since errors was already handled
            throw std::runtime_error{"file is not saveable"};
        }
        env->mainWindow().statusMessage(FString{"saved to "} +
                                        buffer->file()->path().string());
    }
    catch (std::runtime_error &e) {
        env->statusMessage(FString{"Could not save file "} + FString{path} +
                           ": " + e.what());
    }
}

} // namespace

void showDiskConflict(std::shared_ptr<IEnvironment> env, Buffer &buffer) {
    const auto name = buffer.path().filename().string();
    auto text = std::string{};
    switch (buffer.diskState()) {
    case DiskState::InSync:
        return;
    case DiskState::ChangedOnDisk:
        text = name + " changed on disk, not saved: save_overwrite or "
                      "reload_file";
        break;
    case DiskState::DeletedOnDisk:
        text = name + " was deleted on disk; save writes it again";
        break;
    }
    env->mainWindow().statusMessage(FString{text, Palette::error});
}

void saveInteraction(std::shared_ptr<IEnvironment> env) {
    auto &e = env->editor();
    if (e.file() && e.file()->isReadOnly()) {
        env->statusMessage(FString{"This buffer is read-only"});
        return;
    }
    if (e.file()) {
        const auto path = e.file()->path();
        if (!e.save()) {
            if (checkDisk(e.buffer()) != DiskState::InSync) {
                env->mainWindow().saveFailed(path, "changed on disk");
                showDiskConflict(env, e.buffer());
                return;
            }
            env->mainWindow().saveFailed(path, "could not write");
            env->mainWindow().statusMessage(FString{"Could not save "} +
                                            path.string());
            return;
        }
        env->mainWindow().saved(path);
        env->mainWindow().userSaved(e.buffer());
        env->mainWindow().statusMessage(FString{"Saved to "} + path.string());
        return;
    }

    if (env->mainWindow().interactions().isOperationBuffer(&e.buffer())) {
        return;
    }
    if (e.buffer().isUntouchedScratch()) {
        return; // Nothing to save, and no name to ask for (e.g. Ctrl+B).
    }

    auto i = Interaction{};
    i.cursorPosition = {100000, 1};

    auto si = SimpleInteraction{
        "save?",
        {
            {"file", env->project().settings().root / "unnamed.txt"},
            {"overwrite", "ask"},
        }};

    i.text = si.serialize();

    auto buffer = e.buffer().shared_from_this();

    env->mainWindow().interactions().newInteraction(
        i, [buffer](auto &&a, auto &&b) {
            handleUserFileNameResponse(a, b, buffer);
        });
}
