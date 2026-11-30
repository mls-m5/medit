/*
 * Scripted tests. The tests are loaded from a file
 * */
#include "core/icommandrunner.h"
#include "core/jobqueue.h"
#include "core/registers.h"
#include "core/timer.h"
#include "files/memoryfilesystem.h"
#include "files/project.h"
#include "keys/event.h"
#include "mls-unit-test/expect.h"
#include "mls-unit-test/unittest.h"
#include "mock/script/mockenvironment.h"
#include "modes/insertmode.h"
#include "modes/mode.h"
#include "modes/normalmode.h"
#include "modes/visualmode.h"
#include "script/ienvironment.h"
#include "script/standardcommands.h"
#include "text/buffer.h"
#include "text/cursorrangeops.h"
#include "text/position.h"
#include "views/editor.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

static const auto vimPartCommandRegex = std::regex{R"(\[([A-Z])(\-(.*))?\])"};

std::string replaceSpecialKeys(std::string str) {
    auto list = std::vector<std::pair<std::string, std::string>>{
        {"<esc>", "\027"},
    };
    for (auto &rep : list) {
        for (size_t f = 0; ((f = str.find(rep.first)) != std::string::npos);
             ++f) {
            str.replace(f, rep.first.size(), rep.second);
        }
    }
    return str;
}

std::string unescapeCommand(std::string raw) {
    auto ret = std::string{};
    bool isEscape = false;
    for (auto c : raw) {
        if (c == '\\') {
            isEscape = true;
            continue;
        }

        if (isEscape) {
            isEscape = false;

            switch (c) {
            case 'b':
                c = '\b';
                break;
            case 'n':
                c = '\n';
                break;
            case 't':
                c = '\t';
                break;
            }
        }

        ret.push_back(c);
    }

    return replaceSpecialKeys(ret);
}

std::string translateVimMode(char c) {
    switch (c) {
    case 'I':
        return "insert";
    case 'V':
        return "visual";
    case 'B':
        return "visual block";
    }
    return "normal";
}

std::shared_ptr<IMode> createMode(char c) {
    switch (c) {
    case 'I':
        return createInsertMode();
    case 'V':
        return createVisualMode(false);
    case 'B':
        return createVisualMode(true);
    }
    return createNormalMode(false);
}

std::pair<std::string, std::string> diffText(std::string a, std::string b) {

    while (!(a.empty() || b.empty())) {
        if (a.front() == b.front()) {
            a.erase(0, 1);
            b.erase(0, 1);
            continue;
        }
        break;
    }
    while (!(a.empty() || b.empty())) {
        if (a.back() == b.back()) {
            a.pop_back();
            b.pop_back();
            continue;
        }
        break;
    }

    return {a, b};
}

} // namespace

struct VimCodePart : public std::string {
    std::string input;
    std::string mode;
    std::string command;
    Position position;
    std::optional<Position> anchor;

    void finalize() {
        if (empty()) {
            return;
        }
        if (back() == '\n') {
            pop_back();
        }
        input = *this;

        auto match = std::smatch{};
        if (std::regex_search(*this, match, vimPartCommandRegex)) {

            command = unescapeCommand(match[3]);
            mode = match[1];

            // TODO: Handle newlines
            position = getPosition(match.position());

            erase(match.position(), match[0].str().size());
        }

        if (auto f = find("[VA]"); f != std::string::npos) {
            anchor = getPosition(f);

            if (anchor->y() == position.y()) {
                if (anchor->x() < position.x()) {
                    position.x(position.x() - 4);
                }
            }

            erase(f, 4);
        }
    }

    Position getPosition(size_t index) {
        size_t col = 0;
        size_t line = 0;
        for (size_t i = 0; i < size() && i < index; ++i) {
            auto c = at(i);
            if (c == '\n') {
                ++line;
                col = 0;
            }
            else {
                ++col;
            }
        }

        return {col, line};
    }
};

struct VimSubTest : public std::vector<VimCodePart> {};

struct VimTest {
    std::string name;
    std::vector<VimSubTest> tests;
};

/// Split file up in sub-tests
std::vector<VimTest> loadVimTests(
    const std::filesystem::path &directory = "test/res") {

    auto ret = std::vector<VimTest>{};

    auto paths = std::vector<std::filesystem::path>{};
    for (auto &it : std::filesystem::directory_iterator{directory}) {
        paths.push_back(it.path());
    }
    // In a fixed order, so that the output is the same every time.
    std::sort(paths.begin(), paths.end());

    for (auto &path : paths) {
        auto it = std::filesystem::directory_entry{path};
        if (!it.path().filename().string().starts_with("vim") ||
            it.path().extension() != ".md") {
            continue;
        }
        auto file = std::ifstream{it.path()};
        bool isCode = false;

        for (std::string line; std::getline(file, line);) {
            if (line.starts_with("##")) {
                while (!line.empty() &&
                       (line.front() == '#' || line.front() == ' ')) {
                    line.erase(0, 1);
                }
                ret.emplace_back().name = line;
                continue;
            }

            if (line.starts_with("```")) {
                if (!isCode) {
                    ret.back().tests.emplace_back().emplace_back();
                }

                isCode = !isCode;
                continue;
            }

            if (line.starts_with("===") || line.starts_with("---")) {
                ret.back().tests.back().emplace_back();
                continue;
            }

            if (isCode) {
                auto &currentTestPart = ret.back().tests.back().back();
                currentTestPart += line + "\n";
            }
        }
    }

    // We have added extra lines. Lets remove them
    for (auto &test : ret) {
        for (auto &subTest : test.tests) {
            for (auto &part : subTest) {
                part.finalize();
            }
        }
    }

    return ret;
}

namespace {

/// For the project the indentation commands ask for: nothing runs.
class NoCommands : public ICommandRunner {
public:
    CommandResult run(const Command &, const CommandOutput &) override {
        auto result = CommandResult{};
        result.exitCode = 127;
        return result;
    }
    std::unique_ptr<RunningCommand> start(Command,
                                          CommandOutput,
                                          DoneT) override {
        return nullptr;
    }
};

struct TestProject {
    MemoryFileSystem fileSystem;
    NoCommands runner;
    JobQueue jobs;
    JobQueue gui;
    Timer timer;
    Project project{"/vim/.medit.json", fileSystem, runner, jobs, gui, timer};
};

} // namespace

/// Vim's own Ctrl commands go first in these tests, whatever the setting
/// ctrl_keys says for the editor (see ctrlShortcutsFirst).
struct VimCtrlKeys {
    bool previous = ctrlShortcutsFirst;

    VimCtrlKeys() {
        ctrlShortcutsFirst = false;
    }
    ~VimCtrlKeys() {
        ctrlShortcutsFirst = previous;
    }
    VimCtrlKeys(const VimCtrlKeys &) = delete;
    VimCtrlKeys &operator=(const VimCtrlKeys &) = delete;
};

std::shared_ptr<MockEnvironment> createMockEnvironment() {
    auto env = std::make_unique<MockEnvironment>();

    env->mock_standardCommands_0.returnValueRef(StandardCommands::get());
    env->mock_statusMessage_1.onCall(
        [](auto msg) { std::cout << "status message: " << msg << "\n"; });

    return env;
}

void emulateKeyPress(MockEnvironment &env, char c) {
    auto key = Key::Text;

    switch (c) {
    case '\b':
        key = Key::Backspace;
        c = 0;
        break;
    case '\027':
        key = Key::Escape;
        c = 0;
        break;
    }

    env.mock_key_0.onCall([c, key]() { return KeyEvent{key, c}; });
}

struct TestSuitVim : public unittest::StaticTestSuit {
    TestSuitVim() {
        this->testSuitName = "Vim";
        unittest::testResult = &this->testResult;

        for (auto &test : loadVimTests()) {
            newTest(test.name) = [name = test.name, tests = test.tests]() {
                auto vimKeys = VimCtrlKeys{};
                if (name.find("TODO") != std::string::npos) {
                    std::cout << "Test or tested code is not implemented yet"
                              << std::endl;
                    return;
                }
                for (auto &test : tests) {

                    if (test.empty()) {
                        continue;
                    }

                    Registers registers;

                    auto env = createMockEnvironment();
                    env->mock_registers_0.returnValueRef(registers);
                    TestProject project;
                    env->mock_project_0.returnValueRef(project.project);

                    auto buffer = std::make_shared<Buffer>(test.front());
                    auto editor = Editor{nullptr, buffer};

                    editor.cursor(test.front().position);

                    env->mock_editor_0.returnValueRef(editor);

                    auto result = std::string{};
                    auto previous = std::string{};
                    // Also when a command leaves the buffer empty.
                    auto hasRun = false;

                    for (auto &part : test) {
                        if (false) {
                            std::cout << "raw: \n'''" << part.input << "'''\n";
                            std::cout << "part:\n'''" << part << "'''\n";
                            std::cout << "command: " << part.command << "\n";
                            std::cout << "mode: " << part.mode << "\n";
                            std::cout << "pos: " << part.position.x() << ", "
                                      << part.position.y() << "\n";
                        }

                        if (hasRun) {
                            if (false) {
                                std::cout
                                    << "resulting text from previous:\n'''";
                                std::cout << result << "'''" << std::endl;
                                std::cout
                                    << "resulting pos: " << editor.cursor()
                                    << std::endl;
                            }

                            auto diff = diffText(previous, result);

                            EXPECT_EQ(part, result);
                            EXPECT_EQ(part.position, editor.cursor());
                            if (!part.mode.empty()) {
                                EXPECT_EQ(translateVimMode(part.mode.front()),
                                          editor.mode().name());
                            }
                            if (part.mode != "I") {
                                EXPECT_EQ(
                                    registers.load(standardRegister).value,
                                    diff.first);
                            }

                            if (part.anchor) {
                                EXPECT_TRUE(editor.selectionAnchor());
                                EXPECT_EQ(*editor.selectionAnchor(),
                                          *part.anchor);
                            }
                        }

                        auto keys = part.command;
                        editor.cursor(part.position);

                        if (!part.mode.empty()) {
                            editor.mode(createMode(part.mode.front()));
                        }
                        while (!keys.empty()) {
                            emulateKeyPress(*env, keys.front());
                            editor.keyPress(env);
                            keys.erase(0, 1);
                        }

                        result = content({buffer->begin(), buffer->end()});
                        previous = part;
                        hasRun = true;
                        std::cout << "\n";
                    }
                    std::cout.flush();
                }
            };
        }
    }

} TestSuitVim__instance;

namespace {

/// What medit does differently from the expected part, or empty. Text,
/// cursor, mode and the visual anchor are compared; not the registers,
/// since a generated case only knows what vim did to the text.
std::string runGeneratedCase(const VimSubTest &test, Project &project) {
    if (test.size() != 2) {
        return "malformed case: " + std::to_string(test.size()) + " parts";
    }
    auto &start = test.front();
    auto &expected = test.back();

    Registers registers;
    auto env = createMockEnvironment();
    env->mock_registers_0.returnValueRef(registers);
    env->mock_statusMessage_1.onCall([](auto) {});
    env->mock_project_0.returnValueRef(project);
    // The clipboard and other window commands are not part of these cases.
    env->mock_mainWindow_0.nice();
    env->mock_mainWindow_0.onCall([]() -> MainWindow & {
        throw std::runtime_error{"uses the main window"};
    });
    auto buffer = std::make_shared<Buffer>(start);
    // As a file vim opens: the text there is not a change to undo.
    buffer->history().clear();
    auto editor = Editor{nullptr, buffer};
    env->mock_editor_0.returnValueRef(editor);
    editor.cursor(start.position);
    editor.mode(createMode(start.mode.empty() ? 'N' : start.mode.front()));

    try {
        for (auto c : start.command) {
            emulateKeyPress(*env, c);
            editor.keyPress(env);
        }
    }
    catch (std::exception &e) {
        return std::string{"exception: "} + e.what();
    }

    auto ret = std::string{};
    const auto text = std::string{content({buffer->begin(), buffer->end()})};
    if (text != expected) {
        ret +=
            "text: '" + text + "' instead of '" + std::string{expected} + "'; ";
    }
    const auto cursor = editor.cursor().pos();
    if (cursor != expected.position) {
        ret += "cursor: " + std::to_string(cursor.x()) + "," +
               std::to_string(cursor.y()) + " instead of " +
               std::to_string(expected.position.x()) + "," +
               std::to_string(expected.position.y()) + "; ";
    }
    const auto mode = translateVimMode(expected.mode.front());
    if (editor.mode().name() != mode) {
        ret += "mode: " + std::string{editor.mode().name()} + " instead of " +
               mode + "; ";
    }
    if (expected.anchor) {
        const auto anchor = editor.selectionAnchor();
        if (!anchor || anchor->pos() != *expected.anchor) {
            ret += "no or another visual anchor; ";
        }
    }
    return ret;
}

std::set<std::string> loadKnownDifferences(const std::filesystem::path &path) {
    auto ret = std::set<std::string>{};
    auto file = std::ifstream{path};
    for (std::string line; std::getline(file, line);) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        // The name, then a tab and what differed.
        ret.insert(line.substr(0, line.find('\t')));
    }
    return ret;
}

} // namespace

/// The cases generated with real vim by test/vim/generate_vim_tests.py.
/// Differences listed in known_differences.txt are reported but do not fail;
/// MEDIT_WRITE_VIM_DIFFERENCES=1 rewrites that list from the current result.
struct TestSuitVimGenerated : public unittest::StaticTestSuit {
    TestSuitVimGenerated() {
        this->testSuitName = "VimGenerated";
        unittest::testResult = &this->testResult;

        newTest("generated cases behave as in vim") = [] {
            auto vimKeys = VimCtrlKeys{};
            const auto directory = std::filesystem::path{"test/res/vimgen"};
            const auto knownPath = directory / "known_differences.txt";
            const auto known = loadKnownDifferences(knownPath);
            auto differences =
                std::vector<std::pair<std::string, std::string>>{};
            auto newDifferences = std::vector<std::string>{};
            auto fixed = std::vector<std::string>{};
            size_t count = 0;
            TestProject project;
            for (auto &test : loadVimTests(directory)) {
                for (auto &subTest : test.tests) {
                    if (subTest.empty()) {
                        continue;
                    }
                    ++count;
                    if (std::getenv("MEDIT_VIM_TRACE")) {
                        std::cout << "case " << test.name << std::endl;
                    }
                    const auto difference =
                        runGeneratedCase(subTest, project.project);
                    const auto isKnown = known.contains(test.name);
                    if (!difference.empty()) {
                        differences.emplace_back(test.name, difference);
                        if (!isKnown) {
                            newDifferences.push_back(test.name + ": " +
                                                     difference);
                        }
                    }
                    else if (isKnown) {
                        fixed.push_back(test.name);
                    }
                }
            }

            std::cout << count << " generated cases, " << differences.size()
                      << " known or new differences from vim\n";
            for (auto &name : fixed) {
                std::cout << "now as in vim, remove from the known list: "
                          << name << "\n";
            }

            if (std::getenv("MEDIT_WRITE_VIM_DIFFERENCES")) {
                auto file = std::ofstream{knownPath};
                file << "# Generated cases where medit differs from vim, "
                        "with what differed.\n"
                        "# Written by the VimGenerated test with "
                        "MEDIT_WRITE_VIM_DIFFERENCES=1.\n";
                for (auto &[name, difference] : differences) {
                    auto escaped = std::string{};
                    for (auto c : difference) {
                        escaped +=
                            c == '\n' ? std::string{"\\n"} : std::string(1, c);
                    }
                    file << name << "\t" << escaped << "\n";
                }
                return;
            }

            for (auto &difference : newDifferences) {
                std::cout << "new difference: " << difference << "\n";
            }
            EXPECT_TRUE(count > 0);
            EXPECT_TRUE(newDifferences.empty());
        };
    }
} TestSuitVimGenerated__instance;
