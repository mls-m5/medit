#include "core/coreenvironment.h"
#include "core/files.h"
#include "script/ienvironment.h"
#include "script/interaction.h"
#include "script/simpleinteraction.h"
#include "script/staticcommandregister.h"
#include "text/fstring.h"
#include "views/editor.h"
#include "views/mainwindow.h"
#include <filesystem>
#include <memory>

namespace {

void handleUserResponse(std::shared_ptr<IEnvironment> env,
                        const Interaction &i) {
    auto si = SimpleInteraction{};
    si.deserialize(i.text);

    const auto from = std::filesystem::path{si.at("from")};
    const auto to = std::filesystem::path{si.at("to")};
    if (!env->mainWindow().mayUse(to, "rename_file")) {
        return;
    }
    const auto error = env->core().files().rename(from, to, &env->fileSystem());
    if (error.empty()) {
        env->statusMessage(FString{"renamed to " + to.string()});
    }
    else {
        env->statusMessage(FString{"rename failed: " + error});
    }
}

void beginRenameFileInteraction(std::shared_ptr<IEnvironment> env) {
    auto &e = env->editor();
    auto file = e.file();
    if (!file || file->isReadOnly()) {
        env->statusMessage(FString{"rename_file: the buffer has no file"});
        return;
    }

    auto path = file->path();

    auto pathStr = FString{path.string()};

    auto si = SimpleInteraction{"rename file",
                                {
                                    {"from", pathStr},
                                    {"to", pathStr},
                                }};

    env->mainWindow().interactions().newInteraction(
        Interaction{si.serialize(), {4 + pathStr.size(), 2}, "rename file"},
        handleUserResponse);
}

StaticCommandRegister renameReg{"rename_file", beginRenameFileInteraction};

} // namespace
