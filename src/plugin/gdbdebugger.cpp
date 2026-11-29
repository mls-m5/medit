#include "gdbdebugger.h"
#include "plugin/idebugger.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <istream>
#include <mutex>
#include <regex>
#include <string>
#include <string_view>

GdbDebugger::GdbDebugger()
    : _connection{"gdb --interpreter=mi3",
                  [this](std::istream &in) { inputThread(in); },
                  [this]() { gdbExitedUnexpected(); }} {}

std::optional<BreakpointInfo> parseBreakpointLine(const std::string &line) {
    static const auto set =
        std::regex{R"(~"(\d+)\s+breakpoint\s+.* in (.+) at (.+):(\d+))"};
    static const auto pending =
        std::regex{R"(~"(\d+)\s+breakpoint\s+.*<PENDING>\s+(.+):(\d+))"};
    auto match = std::smatch{};
    if (std::regex_search(line, match, set)) {
        return BreakpointInfo{
            .breakpointNumber = std::stoi(match[1].str()),
            .functionSignature = match[2].str(),
            .filePath = match[3].str(),
            .lineNumber = std::stoul(match[4].str()) - 1,
        };
    }
    if (std::regex_search(line, match, pending)) {
        return BreakpointInfo{
            .breakpointNumber = std::stoi(match[1].str()),
            .functionSignature = {},
            .filePath = match[2].str(),
            .lineNumber = std::stoul(match[3].str()) - 1,
        };
    }
    return std::nullopt;
}

std::filesystem::path GdbDebugger::sourcePath(
    const std::filesystem::path &file) const {
    if (file.is_absolute()) {
        return file;
    }
    // The file breakpoints were asked for that ends with it.
    for (auto &asked : _breakpointFiles) {
        auto a = std::vector<std::filesystem::path>{asked.begin(), asked.end()};
        auto f = std::vector<std::filesystem::path>{file.begin(), file.end()};
        if (f.size() <= a.size() &&
            std::equal(f.rbegin(), f.rend(), a.rbegin())) {
            return asked;
        }
    }
    return _workingDirectory.empty() ? file : _workingDirectory / file;
}

std::string gdbArguments(const std::string &arguments) {
    return "set args " + (arguments.empty() ? "" : arguments + " ") +
           "< /dev/null";
}

bool GdbDebugger::doesSupport(std::filesystem::path extension) {
    return extension == ".cpp" || extension == ".go";
}

void GdbDebugger::command(std::string_view c) {
    std::string command{c};
    _debugArgs = {};

    if (auto f = command.find(' '); f != std::string::npos) {
        _debugArgs = command.substr(f + 1);
        _debugCommand = command.substr(0, f);
    }
    else {
        _debugCommand = command;
    }
}

void GdbDebugger::workingDirectory(std::filesystem::path path) {
    _workingDirectory = path;
}

void GdbDebugger::applicationOutputCallback(
    std::function<void(std::string_view)> f) {
    _applicationOutputCallback = f;
}

void GdbDebugger::debuggerOutputCallback(
    std::function<void(std::string_view)> f) {
    _debuggerOutputCallback = f;
}

void GdbDebugger::gdbStatusCallback(std::function<void(std::string_view)> f) {
    _gdbStatusCallback = f;
}

GdbDebugger::~GdbDebugger() {
    _isRunning = false;
    _applicationOutputCallback = {};
    _callback = {};
    _gdbStatusCallback = {};
    _connection.send("quit\n");
}

void GdbDebugger::run() {
    if (_currentState == DebuggerState::Paused) {
        cont();
        return;
    }

    if (_debugCommand.empty()) {
        if (_applicationOutputCallback) {
            _applicationOutputCallback(
                "no debug.command specified in .medit file");
            return;
        }
    }

    if (!_workingDirectory.empty()) {
        sendCommand("cd " +
                    std::filesystem::absolute(_workingDirectory).string() + "");

        if (waitForDone() == Error) {
            return;
        }
    }
    sendCommand("file " + _debugCommand);
    if (waitForDone() == Error) {
        return;
    }
    // The program's stdin is not gdb's: gdb reads our commands from that
    // pipe, and a program that reads stdin (medit --cli) would take them.
    sendCommand(gdbArguments(_debugArgs));
    if (waitForDone() == Error) {
        return;
    }

    updateBreakpointInfo();

    _connection.send("run &");
}

void GdbDebugger::pause() {
    _connection.send("interrupt");
}

void GdbDebugger::stop() {
    _connection.send("quit");
    _connection.closePipes();
}

void GdbDebugger::cont() {
    _connection.send("c &");
}

void GdbDebugger::stepInto() {
    _connection.send("step &");
}

void GdbDebugger::stepOver() {
    _connection.send("n &");
}

void GdbDebugger::stepOut() {
    _connection.send("finish &");
}

void GdbDebugger::stateCallback(std::function<void(DebuggerState)> f) {
    _callback = f;
}

void GdbDebugger::breakpointListCallback(
    std::function<void(const BreakpointList)> f) {
    _breakpointListCallback = f;
}

void GdbDebugger::toggleBreakpoint(SourceLocation loc) {
    if (deleteBreakpoint(loc)) {
        return;
    }
    setBreakpoint(loc);
}

void GdbDebugger::updateBreakpointInfo() {
    // We cannot simply clear the list since we need to send a message to those
    // who need to remove breakpoints
    for (auto &it : _breakpointInfos) {
        it.second.clear();
    }
    sendCommand("info b"); // Request information about all set breakpoints
    // New breakpoint infos will be added in the input thread
    waitForDone();

    if (_breakpointListCallback) {
        _breakpointListCallback(_breakpointInfos);
    }
}

void GdbDebugger::setBreakpoint(SourceLocation loc) {
    // -f: pending until the program is loaded, so that breakpoints can be
    // set before it runs.
    sendCommand("-break-insert -f " + loc.path.string() + ":" +
                std::to_string(loc.position.y() + 1));
    if (std::find(_breakpointFiles.begin(), _breakpointFiles.end(), loc.path) ==
        _breakpointFiles.end()) {
        _breakpointFiles.push_back(loc.path);
    }
    waitForDone();
    updateBreakpointInfo();
}

bool GdbDebugger::deleteBreakpoint(SourceLocation loc) {
    auto didFind = false;
    for (auto &file : _breakpointInfos) {
        auto ec = std::error_code{};
        if (!std::filesystem::equivalent(file.first, loc.path, ec)) {
            continue;
        }
        for (size_t i = 0; i < file.second.size();) {
            auto &info = file.second.at(i);
            if (loc.position.y() == info.lineNumber) {
                sendCommand("delete breakpoint " +
                            std::to_string(info.breakpointNumber));
                waitForDone();
                file.second.erase(file.second.begin() + i);
                didFind = true;
            }
            else {
                ++i;
            }
        }
        break; // Only do one file
    }

    if (didFind) {
        updateBreakpointInfo();
    }
    return didFind;
}

void GdbDebugger::sendCommand(const std::string &command) {
    {
        // Before it is sent: the answer can come before waitForDone().
        auto lock = std::lock_guard{_waitMutex};
        _isWaiting = true;
        _waitResult = Done;
    }
    _connection.send(command);
}

GdbDebugger::WaitResult GdbDebugger::waitForDone() {
    using namespace std::chrono_literals;
    auto lock = std::unique_lock{_waitMutex};
    // Not forever: this runs on the GUI thread.
    if (!_waitVar.wait_for(lock, 10s, [this] { return !_isWaiting; })) {
        _isWaiting = false;
        return Error;
    }
    return _waitResult;
}

void GdbDebugger::changeState(DebuggerState state) {
    _currentState = state.state;
    if (_callback) {
        _callback(state);
    }
}

void GdbDebugger::gdbExitedUnexpected() {
    if (_gdbStatusCallback) {
        _gdbStatusCallback("gdb exited");
    }
    _isRunning = false;
    // TODO: Make sure that this works
}

void GdbDebugger::inputThread(std::istream &in) {
    std::smatch matches;

    for (std::string line; std::getline(in, line);) {
        if (!_isRunning) {
            return;
        }
        if (line.empty()) {
            continue;
        }
        if (line.back() == '\r') {
            line.pop_back();
        }
        // "^done", or with results: "^done,bkpt={...}" (-break-insert).
        if (line == "^done" || line.starts_with("^done,")) {
            auto lock = std::lock_guard{_waitMutex};
            if (_isWaiting) {
                _isWaiting = false;
                _waitResult = Done;
                _waitVar.notify_one();
            }
        }
        if (line.rfind("^error", 0) == 0) {
            auto lock = std::lock_guard{_waitMutex};
            if (_isWaiting) {
                _isWaiting = false;
                _waitResult = Error;
                _waitVar.notify_one();
            }
        }

        if (line.rfind('=', 0) == 0) {
            if (_gdbStatusCallback) {
                _gdbStatusCallback(line.substr(1, line.find(',')));
            }
        }

        if (line.starts_with("~")) {
            if (auto info = parseBreakpointLine(line)) {
                const auto file = sourcePath(info->filePath);
                info->filePath = file.string();
                _breakpointInfos[file].push_back(std::move(*info));
            }
        }

        if (line == "^running") {
            auto state = DebuggerState{};
            state.state = DebuggerState::Running;
            changeState(state);
        }

        // Example line:
        // Exception:
        // *stopped,reason="signal-received",signal-name="SIGABRT",signal-meaning="Aborted",frame={addr="0x00007ffff78969fc",func="__pthread_kill_implementation",args=[{name="no_tid",value="0"},{name="signo",value="6"},{name="threadid",value="140737352606656"}],file="./nptl/pthread_kill.c",fullname="./nptl/./nptl/pthread_kill.c",line="44",arch="i386:x86-64"},thread-id="1",stopped-threads="all",core="9"
        // After step:
        // *stopped,reason="breakpoint-hit",disp="keep",bkptno="1",frame={addr="0x000055555555534c",func="main",args=[{name="argc",value="1"},{name="argv",value="0x7fffffffe448"}],file="/home/mattias/Prog/Experiment/observable-pointer/src/main.cpp",fullname="/home/mattias/Prog/Experiment/observable-pointer/src/main.cpp",line="18",arch="i386:x86-64"},thread-id="1",stopped-threads="all",core="25"
        static const auto stopExpression = std::regex(
            R"_(stopped,reason="([^"]+)",.*?addr="([^"]+)",.*?func="([^"]+)",.*?file="([^"]+)",.*?fullname="([^"]+)",.*?line="([^"]+)")_");
        if (std::regex_search(line, matches, stopExpression)) {
            auto fullName = matches[5].str();
            auto line = matches[6].str();

            auto state = DebuggerState{};
            state.location.position = {0, std::stoul(line) - 1};
            state.location.path = fullName;

            state.state = DebuggerState::Paused;
            changeState(state);
        }
        else if (line.rfind("*stopped", 0) == 0) {
            changeState({});
        }

        if (_applicationOutputCallback) {
            // TODO: Separate applcation output from gdb output with gdb tty
            // command and special pipes

            bool isGdbOutput = false;

            if (!line.empty()) {
                auto first = line.front();
                switch (first) {
                case '^':
                case '*':
                case '+':
                case '=':
                case '~':
                case '@':
                case '&':
                    isGdbOutput = true;
                    break;
                default:
                    break;
                }
            }

            if (line.starts_with("(gdb)")) {
                isGdbOutput = true;
            }

            if (isGdbOutput) {
                _debuggerOutputCallback(line);
            }
            else {
                _applicationOutputCallback(line);
            }
        }

        // Implement the regex logic here:
    }
}
