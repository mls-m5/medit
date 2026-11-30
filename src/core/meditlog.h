#pragma once

#include "logtype.h"
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

/// medit's log (docs/logging-design.md): messages on channels, delivered to
/// the sinks whose filter they match (the consoles, the status line, the
/// terminal the server runs in). Safe from any thread; no sink is called with
/// the log's lock held, so a sink may log.

enum class LogLevel {
    debug,
    info,
    warning,
    error,
};

/// Where a message comes from. A name, so that plugins may add their own.
namespace Channel {
constexpr std::string_view editor = "editor";
constexpr std::string_view status = "status"; ///< For the status line
constexpr std::string_view server = "server"; ///< Connections and users
constexpr std::string_view build = "build";
constexpr std::string_view lsp = "lsp";
constexpr std::string_view git = "git";
constexpr std::string_view debugger = "debugger";
constexpr std::string_view out = "stdout"; ///< Written to std::cout
constexpr std::string_view err = "stderr"; ///< Written to std::cerr
} // namespace Channel

struct LogMessage {
    std::string channel;
    LogLevel level = LogLevel::info;
    std::string text;
    /// About one user's action (a shared session): only for them
    std::optional<size_t> user;
    std::chrono::system_clock::time_point time =
        std::chrono::system_clock::now();
};

struct LogFilter {
    /// The channels to take; empty: all
    std::vector<std::string> channels;
    LogLevel lowest = LogLevel::debug;
    /// Messages for this user or for nobody; unset: everyone's
    std::optional<size_t> user;

    bool matches(const LogMessage &message) const;
};

using LogSink = std::function<void(const LogMessage &)>;

/// Messages logged before any sink was added are given to it now (those
/// that match). @return an id for removeLogSink
size_t addLogSink(LogFilter filter, LogSink sink);
void removeLogSink(size_t id);

void logMessage(LogMessage message);

/// One message, sent when it is destroyed (at the end of the statement):
///   log(Channel::server) << "user " << id << " connected";
class LogLine {
public:
    LogLine(std::string_view channel, LogLevel level);
    LogLine(const LogLine &) = delete;
    LogLine(LogLine &&) = delete;
    LogLine &operator=(const LogLine &) = delete;
    LogLine &operator=(LogLine &&) = delete;
    ~LogLine();

    template <typename T>
    LogLine &operator<<(const T &value) {
        _text << value;
        return *this;
    }

    /// Only for this user (a shared session)
    LogLine &user(size_t id) {
        _message.user = id;
        return *this;
    }

private:
    LogMessage _message;
    std::ostringstream _text;
};

inline LogLine log(std::string_view channel, LogLevel level = LogLevel::info) {
    return LogLine{channel, level};
}

/// The terminal medit runs in (the process's stderr as it was before
/// std::cerr was redirected into the log)
std::ostream &terminalStream();

/// Writes each message as a line on the terminal ("medit: ...")
LogSink terminalSink();

// ---- The first interface, on top of the above: the editor and status
// channels, and one callback for the consoles.

namespace impl {

void logInternal(LogType, std::string text);

}

template <typename... Args>
void log(LogType type, const Args &...args) {
    auto ss = std::ostringstream{};

    (ss << ... << args);

    impl::logInternal(type, std::move(ss).str());
}

template <typename... Args>
void logInfo(const Args &...args) {
    log(LogType::Info, args...);
}

template <typename... Args>
void logError(const Args &...args) {
    log(LogType::Error, args...);
}

template <typename... Args>
void logStatusMessage(const Args &...args) {
    log(LogType::StatusMessage, args...);
}

/// Redirects std::cout and std::cerr into the log, and gives `callback`
/// every channel but the server's. One at a time.
void subscribeToLog(std::function<void(LogType, std::string_view)> callback);
void unsubscribeToLog();
