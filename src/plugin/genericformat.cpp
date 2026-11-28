#include "plugin/genericformat.h"
#include "core/os.h"
#include "files/extensions.h"
#include "files/file.h"
#include "text/buffer.h"
#include "views/editor.h"
#include <iostream>
#include <string>

namespace {

std::string findLatestClangFormat() {
    for (int i = 30; i > 5; --i) {
        auto command = "clang-format-" + std::to_string(i);
        if (hasCommand(command)) {
            return command;
        }
    }

    if (hasCommand("clang-format")) {
        return "clang-format";
    }

    return {};
}

} // namespace

std::optional<Command> GenericFormat::formatCommand(
    const std::filesystem::path &path) {
    auto command = [&path](std::vector<std::string> arguments) {
        return Command{std::move(arguments), path.parent_path()};
    };

    if (isCpp(path) || isC(path) || isJs(path) || isJava(path) ||
        isCSharp(path)) {
        auto clang = findLatestClangFormat();
        if (clang.empty()) {
            // TODO: Print error message
            return {};
        }
        // The name finds the .clang-format file and the language.
        return command({clang, "--assume-filename=" + path.string()});
    }

    if (isHtml(path) || isXml(path) || isSvg(path)) {
        if (!hasCommand("tidy")) {
            return {};
        }
        auto arguments = std::vector<std::string>{
            "tidy", "-q", "-indent", "--tidy-mark", "no"};
        if (!isHtml(path)) {
            arguments.push_back("-xml");
        }
        return command(std::move(arguments));
    }

    if (isGo(path)) {
        if (!hasCommand("gofmt")) {
            return {};
        }
        return command({"gofmt"});
    }

    if (isCmakeLists(path)) {
        if (!hasCommand("cmake-format")) {
            return {};
        }
        return command({"cmake-format", "-"});
    }

    // Python and Rust were always handled, also when the tool is missing; the
    // console then shows that it could not be started.
    if (isPython(path)) {
        return command({"black", "-q", "-"});
    }

    if (isRust(path)) {
        return command({"rustfmt", "--emit", "stdout"});
    }

    return {};
}

bool GenericFormat::isSuccess(const Command &command, int exitCode) {
    if (exitCode == 0) {
        return true;
    }
    return exitCode == 1 && !command.arguments.empty() &&
           command.arguments.front() == "tidy";
}

std::optional<std::string> GenericFormat::formatText(
    const std::filesystem::path &path,
    const std::string &text,
    std::string &errors) {
    auto command = formatCommand(path);
    if (!command) {
        return std::nullopt;
    }
    command->input = text;
    auto result = _runner.run(*command);
    errors = std::move(result.errors);
    if (!isSuccess(*command, result.exitCode)) {
        return std::nullopt;
    }
    if (result.output.empty() && !text.empty()) {
        return std::nullopt;
    }
    return std::move(result.output);
}

bool GenericFormat::format(Editor &editor) {
    auto path = editor.path();
    if (path.empty()) {
        return false;
    }

    if (isMsk(path)) {
        // Todo implement this
        return true;
    }

    path = std::filesystem::absolute(path);
    if (!formatCommand(path)) {
        return false;
    }

    // In memory: the result replaces only the changed lines, as one undo
    // step, and the cursor follows the text. Saving is left to the caller.
    auto &buffer = editor.buffer();
    const auto input = fileBytes(buffer);
    auto errors = std::string{};
    auto formatted = formatText(path, input, errors);
    if (!errors.empty()) {
        std::cerr << errors; // To the console, as before.
    }
    if (!formatted) {
        std::cerr << "formatting " << path.filename().string() << " failed"
                  << std::endl;
        return true;
    }
    // fileBytes added a final newline the buffer does not have.
    if (input.size() != buffer.text().size() && !formatted->empty() &&
        formatted->back() == '\n') {
        formatted->pop_back();
    }
    buffer.replaceText(*formatted);

    return true;
}
