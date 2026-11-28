#include "core/icommandrunner.h"
#include "mls-unit-test/unittest.h"
#include "plugin/genericformat.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "views/editor.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace generic_format_test {

/// A directory with fake tools that replaces PATH while it exists.
/// Scripts for fake tools run with only this directory in PATH, so they call
/// other programs by their full path.
struct FakeTools {
    std::filesystem::path path;
    std::optional<std::string> previousPath;

    FakeTools() {
        auto pattern = (std::filesystem::temp_directory_path() /
                        "medit-format-test-XXXXXX")
                           .string();
        const auto *created = mkdtemp(pattern.data());
        if (!created) {
            throw std::runtime_error("Cannot create temporary directory");
        }
        path = std::filesystem::canonical(created);
        if (const auto *current = std::getenv("PATH")) {
            previousPath = current;
        }
        setenv("PATH", (path / "bin").c_str(), 1);
        std::filesystem::create_directory(path / "bin");
    }

    ~FakeTools() {
        if (previousPath) {
            setenv("PATH", previousPath->c_str(), 1);
        }
        else {
            unsetenv("PATH");
        }
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    void add(const std::string &name, const std::string &script = "") {
        const auto file = path / "bin" / name;
        std::ofstream{file} << "#!/bin/sh\n" << script;
        std::filesystem::permissions(file, std::filesystem::perms::owner_all);
    }
};

std::vector<std::string> arguments(const std::optional<Command> &command) {
    return command ? command->arguments : std::vector<std::string>{};
}

using Arguments = std::vector<std::string>;

} // namespace generic_format_test

TEST_SUIT_BEGIN(GenericFormat)

TEST_CASE("each file type gets a formatter that reads stdin") {
    using generic_format_test::Arguments;
    generic_format_test::FakeTools tools;
    tools.add("clang-format");
    tools.add("clang-format-17");
    tools.add("tidy");
    tools.add("gofmt");
    tools.add("cmake-format");

    const auto cpp = std::string{"/src/say \"hi\" $x `y`.cpp"};
    const auto cppCommand = GenericFormat::formatCommand(cpp);
    EXPECT_TRUE(generic_format_test::arguments(cppCommand) ==
                (Arguments{"clang-format-17", "--assume-filename=" + cpp}));
    // In the file's directory, where tools look for their settings.
    ASSERT_EQ(cppCommand->workingDirectory, std::filesystem::path{"/src"});
    EXPECT_TRUE(generic_format_test::arguments(
                    GenericFormat::formatCommand("/a b/page.html")) ==
                (Arguments{"tidy", "-q", "-indent", "--tidy-mark", "no"}));
    EXPECT_TRUE(
        generic_format_test::arguments(
            GenericFormat::formatCommand("/a/data.xml")) ==
        (Arguments{"tidy", "-q", "-indent", "--tidy-mark", "no", "-xml"}));
    EXPECT_TRUE(generic_format_test::arguments(GenericFormat::formatCommand(
                    "/a/main.go")) == (Arguments{"gofmt"}));
    EXPECT_TRUE(generic_format_test::arguments(GenericFormat::formatCommand(
                    "/a/CMakeLists.txt")) == (Arguments{"cmake-format", "-"}));
    EXPECT_TRUE(generic_format_test::arguments(GenericFormat::formatCommand(
                    "/a/x.py")) == (Arguments{"black", "-q", "-"}));
    EXPECT_TRUE(generic_format_test::arguments(GenericFormat::formatCommand(
                    "/a/x.rs")) == (Arguments{"rustfmt", "--emit", "stdout"}));
}

TEST_CASE("missing tools and unknown files give no command") {
    generic_format_test::FakeTools tools; // Empty PATH directory.
    EXPECT_FALSE(GenericFormat::formatCommand("/a/x.cpp").has_value());
    EXPECT_FALSE(GenericFormat::formatCommand("/a/x.html").has_value());
    EXPECT_FALSE(GenericFormat::formatCommand("/a/x.go").has_value());
    EXPECT_FALSE(GenericFormat::formatCommand("/a/CMakeLists.txt").has_value());
    EXPECT_FALSE(GenericFormat::formatCommand("/a/notes.unknown").has_value());

    tools.add("clang-format");
    ASSERT_EQ(
        generic_format_test::arguments(GenericFormat::formatCommand("/a/x.cpp"))
            .front(),
        "clang-format");
}

TEST_CASE("formatting works on the buffer's text, not the file") {
    generic_format_test::FakeTools tools;
    // Uppercases stdin, like a formatter that changes every line.
    tools.add("gofmt",
              "/usr/bin/tr a-z A-Z\n"
              "echo 'warning from formatter' >&2\n");

    const auto file = tools.path / "say \"hi\" $HOME `x`.go";
    std::ofstream{file} << "one\ntwo\n";
    auto buffer = std::shared_ptr<Buffer>{Buffer::open(file)};
    auto editor = Editor{nullptr, buffer};
    editor.cursor(Cursor{*buffer, 1, 1});
    insert(Cursor{*buffer, 0, 0}, FString{"mine "});
    buffer->history().markMajor();
    const auto before = buffer->text();

    auto runner = createCommandRunner();
    auto format = GenericFormat{*runner};
    EXPECT_TRUE(format.format(editor));
    ASSERT_EQ(buffer->text(), "MINE ONE\nTWO\n");
    // Nothing written: saving is a separate step.
    auto content = std::string{};
    std::getline(std::ifstream{file}, content);
    ASSERT_EQ(content, "one");
    // One undo step back.
    buffer->history().undoMajor();
    ASSERT_EQ(buffer->text(), before);
}

TEST_CASE("a failing formatter leaves the buffer alone") {
    generic_format_test::FakeTools tools;
    auto runner = createCommandRunner();
    auto format = GenericFormat{*runner};
    const auto file = tools.path / "a.go";
    std::ofstream{file} << "keep\n";
    auto buffer = std::shared_ptr<Buffer>{Buffer::open(file)};
    auto editor = Editor{nullptr, buffer};

    tools.add("gofmt", "echo 'syntax error' >&2\nexit 2\n");
    EXPECT_TRUE(format.format(editor)); // Handled, but nothing changed.
    ASSERT_EQ(buffer->text(), "keep\n");
    auto errors = std::string{};
    EXPECT_FALSE(format.formatText(file, "keep\n", errors).has_value());
    ASSERT_EQ(errors, "syntax error\n");

    // Succeeding without output would empty the buffer: not used.
    tools.add("gofmt", "/usr/bin/cat > /dev/null\n");
    EXPECT_TRUE(format.format(editor));
    ASSERT_EQ(buffer->text(), "keep\n");

    // tidy exits with 1 for warnings; that still counts.
    tools.add("tidy", "/usr/bin/cat\nexit 1\n");
    EXPECT_TRUE(format.formatText(tools.path / "a.html", "<p>\n", errors) ==
                std::optional<std::string>{"<p>\n"});
}

TEST_SUIT_END
