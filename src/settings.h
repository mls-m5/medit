#pragma once

#include "core/version.h"
#include <chrono>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

enum class UiStyle {
    Terminal,
    Matgui,
    Remote,
    FifoClient,
    FifoServer,
    TcpClient,
    TcpServer,
    Canvas, ///< In a browser: drawn with the canvas' own text (--canvas)
};

struct Settings {
    std::filesystem::path file;
    UiStyle style = UiStyle::Matgui;
    /// The screen in the terminal rather than a window: --cli, or no
    /// display. Kept apart from `style`, which --connect also sets, so that a
    /// thin client can be run in a terminal (--connect tcp --cli).
    bool terminal = false;
    int port = 4304;
    std::string address = "localhost";
    bool enablePerformanceProfiling = false;
    /// --keymap: "vim" or "human" for this session, whatever the settings say.
    std::string keymap;
    /// --no-welcome: no start screen when started without a file.
    bool showWelcome = true;
    /// --keep-running: a server goes on when everyone has left.
    bool keepRunning = false;
    /// --linger: how long a server waits for someone to come back after the
    /// last connection dropped (quitting stops it at once).
    std::chrono::seconds linger{300};

    static constexpr auto helpStr = R"_(
medit text editor

usage:

medit -[flags] [file]

On Linux, terminal mode is selected automatically when neither DISPLAY nor
WAYLAND_DISPLAY is set to a nonempty value. Explicit UI flags override this.

flags:

--gui                 force start with graphic interface
--cli                 start in terminal (also a thin client: --connect tcp --cli)
--help -h             print this string
--version             print medit's version
--connect [fifo|tcp]  connect to server selected protocol
--host [fifo|tcp]     start server on selected protocol
--remote              test serialize screen
--port -p <port>      set port number for tcp connection
--addr <address>      the server to connect to, or for --host the address
                      to listen on (localhost: only this machine)
--keep-running        a server goes on when everyone has left
--linger <seconds>    how long a server waits for a dropped user to come
                      back before it stops (300)
--profiling           enable performance profiling
--keymap vim|human    vim's modes or human mode, for this session only
--no-welcome          no start screen when started without a file
--canvas              in a browser: draw with the canvas' text, not SDL

    )_";

    Settings(int argc, char **argv) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
        const auto *display = std::getenv("DISPLAY");
        const auto *waylandDisplay = std::getenv("WAYLAND_DISPLAY");
        if ((!display || !*display) && (!waylandDisplay || !*waylandDisplay)) {
            style = UiStyle::Terminal;
            terminal = true;
        }
#endif
        if (argc < 1) {
            return;
        }
        auto args = std::vector<std::string>{argv + 1, argv + argc};

        for (size_t i = 0; i < args.size(); ++i) {
            auto arg = args.at(i);

            // --cli and --gui choose the screen, and leave a connection
            // (--connect, --host) given before them as it is
            auto connects = [this] {
                return style == UiStyle::FifoClient ||
                       style == UiStyle::TcpClient ||
                       style == UiStyle::FifoServer ||
                       style == UiStyle::TcpServer;
            };

            if (arg == "--gui") {
                if (!connects()) {
                    style = UiStyle::Matgui;
                }
                terminal = false;
            }
            else if (arg == "--cli") {
                if (!connects()) {
                    style = UiStyle::Terminal;
                }
                terminal = true;
            }
            else if (arg == "--remote") {
                style = UiStyle::Remote;
            }
            else if (arg == "--connect") {
                auto type = args.at(++i);
                if (type == "fifo") {
                    style = UiStyle::FifoClient;
                }
                else if (type == "tcp") {
                    style = UiStyle::TcpClient;
                }
                else {
                    std::cerr << "invalid connection type (use fifo or tcp) "
                              << type << "\n";
                    std::exit(1);
                }
            }
            else if (arg == "--host") {
                auto type = args.at(++i);
                if (type == "fifo") {
                    style = UiStyle::FifoServer;
                }
                else if (type == "tcp") {
                    style = UiStyle::TcpServer;
                }
                else {
                    std::cerr << "invalid connection type (use fifo or tcp) "
                              << type << "\n";
                    std::exit(1);
                }
            }
            else if (arg == "--addr") {
                address = args.at(++i);
            }
            else if (arg == "--keep-running") {
                keepRunning = true;
            }
            else if (arg == "--linger" && i + 1 < args.size()) {
                linger = std::chrono::seconds{std::stoi(args.at(++i))};
            }
            else if (arg == "--port" || arg == "-p") {
                port = std::stoi(args.at(++i));
            }
            else if (arg == "--profiling") {
                enablePerformanceProfiling = true;
            }
            else if (arg == "--keymap" && i + 1 < args.size()) {
                keymap = args.at(++i);
            }
            else if (arg == "--canvas") {
                style = UiStyle::Canvas;
            }
            else if (arg == "--no-welcome") {
                showWelcome = false;
            }
            else if (arg == "--version") {
                std::cout << "medit " << meditVersion().text() << std::endl;
                std::exit(0);
            }
            else if (arg == "--help" || arg == "-h") {
                std::cout << "medit " << meditVersion().text() << "\n"
                          << helpStr << std::endl;
                std::exit(0);
            }
            else {
                if (arg.rfind('-', 0) != 0) {
                    file = args.at(i);
                }
                else {
                    std::cerr << helpStr << "\n";
                    std::cerr << "invalid argument " << arg << "\n";
                    std::exit(1);
                }
            }
        }
    }
};
