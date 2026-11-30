#include "meditlog.h"
#include "core/logtype.h"
#include <algorithm>
#include <deque>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <streambuf>
#include <string>

namespace {

/// A stream buffer whose lines become messages on a channel
class ChannelStreamBuf : public std::streambuf {
public:
    ChannelStreamBuf(std::string_view channel, LogLevel level)
        : _channel{channel}
        , _level{level} {}

protected:
    int_type overflow(int_type ch) override {
        if (ch != traits_type::eof()) {
            _line += static_cast<char>(ch);
            if (ch == '\n') {
                flushLine();
            }
        }
        return ch;
    }

    int sync() override {
        if (!_line.empty()) {
            flushLine();
        }
        return 0;
    }

private:
    void flushLine() {
        logMessage({.channel = _channel, .level = _level, .text = _line});
        _line.clear();
    }

    std::string _channel;
    LogLevel _level;
    std::string _line;
};

class Log {
public:
    ~Log() {
        // std::cout and std::cerr must not go on into the buffers below.
        if (originalOut) {
            std::cout.rdbuf(originalOut);
        }
        if (originalError) {
            std::cerr.rdbuf(originalError);
        }
        // Messages no sink took: on the terminal, as nothing else will
        // show them.
        for (auto &message : _waiting) {
            writeToTerminal(message);
        }
    }

    static Log &instance() {
        static Log log;
        return log;
    }

    void log(LogMessage message) {
        auto sinks = std::vector<std::shared_ptr<LogSink>>{};
        {
            auto lock = std::lock_guard{_mutex};
            if (_sinks.empty()) {
                _waiting.push_back(std::move(message));
                if (_waiting.size() > maxWaiting) {
                    _waiting.pop_front();
                }
                return;
            }
            for (auto &[id, entry] : _sinks) {
                if (entry.first.matches(message)) {
                    sinks.push_back(entry.second);
                }
            }
        }
        // Not under the lock: a sink may log.
        for (auto &sink : sinks) {
            (*sink)(message);
        }
    }

    size_t add(LogFilter filter, LogSink sink) {
        auto shared = std::make_shared<LogSink>(std::move(sink));
        auto taken = std::vector<LogMessage>{};
        size_t id = 0;
        {
            auto lock = std::lock_guard{_mutex};
            id = ++_lastId;
            auto it = std::stable_partition(
                _waiting.begin(), _waiting.end(), [&](const auto &message) {
                    return !filter.matches(message);
                });
            taken.assign(std::make_move_iterator(it),
                         std::make_move_iterator(_waiting.end()));
            _waiting.erase(it, _waiting.end());
            _sinks.emplace(id, std::pair{std::move(filter), shared});
        }
        for (auto &message : taken) {
            (*shared)(message);
        }
        return id;
    }

    void remove(size_t id) {
        auto lock = std::lock_guard{_mutex};
        _sinks.erase(id);
    }

    /// The process's stderr before any redirection: set at the first use,
    /// which is before subscribeToLog changes std::cerr.
    std::streambuf *terminalBuffer() {
        return _terminalBuffer;
    }

    void writeToTerminal(const LogMessage &message) {
        auto lock = std::lock_guard{_terminalMutex};
        auto out = std::ostream{_terminalBuffer};
        out << "medit: " << message.text;
        if (message.text.empty() || message.text.back() != '\n') {
            out << '\n';
        }
        out.flush();
    }

    ChannelStreamBuf outBuffer{Channel::out, LogLevel::info};
    ChannelStreamBuf errorBuffer{Channel::err, LogLevel::error};
    std::streambuf *originalOut = nullptr;
    std::streambuf *originalError = nullptr;
    size_t legacySink = 0;

private:
    /// Kept for a sink that comes later; the oldest are dropped
    static constexpr size_t maxWaiting = 1000;

    std::mutex _mutex;
    std::map<size_t, std::pair<LogFilter, std::shared_ptr<LogSink>>> _sinks;
    std::deque<LogMessage> _waiting;
    size_t _lastId = 0;

    std::mutex _terminalMutex;
    std::streambuf *_terminalBuffer = std::cerr.rdbuf();
};

LogType legacyType(const LogMessage &message) {
    if (message.channel == Channel::status) {
        return LogType::StatusMessage;
    }
    return message.level >= LogLevel::error ? LogType::Error : LogType::Info;
}

} // namespace

bool LogFilter::matches(const LogMessage &message) const {
    if (message.level < lowest) {
        return false;
    }
    if (user && message.user && *user != *message.user) {
        return false;
    }
    return channels.empty() ||
           std::find(channels.begin(), channels.end(), message.channel) !=
               channels.end();
}

size_t addLogSink(LogFilter filter, LogSink sink) {
    return Log::instance().add(std::move(filter), std::move(sink));
}

void removeLogSink(size_t id) {
    Log::instance().remove(id);
}

void logMessage(LogMessage message) {
    Log::instance().log(std::move(message));
}

LogLine::LogLine(std::string_view channel, LogLevel level) {
    _message.channel = channel;
    _message.level = level;
}

LogLine::~LogLine() {
    _message.text = std::move(_text).str();
    logMessage(std::move(_message));
}

std::ostream &terminalStream() {
    static auto stream = std::ostream{Log::instance().terminalBuffer()};
    return stream;
}

LogSink terminalSink() {
    return [](const LogMessage &message) {
        Log::instance().writeToTerminal(message);
    };
}

void impl::logInternal(LogType type, std::string text) {
    auto message = LogMessage{.channel = std::string{Channel::editor},
                              .level = LogLevel::info,
                              .text = std::move(text)};
    if (type == LogType::StatusMessage) {
        message.channel = Channel::status;
        std::replace(message.text.begin(), message.text.end(), '\n', ' ');
    }
    if (type == LogType::Error) {
        message.level = LogLevel::error;
    }
    logMessage(std::move(message));
}

void subscribeToLog(std::function<void(LogType, std::string_view)> callback) {
    auto &log = Log::instance();
    unsubscribeToLog();
    log.originalOut = std::cout.rdbuf(&log.outBuffer);
    log.originalError = std::cerr.rdbuf(&log.errorBuffer);
    auto filter = LogFilter{.channels = {std::string{Channel::editor},
                                         std::string{Channel::status},
                                         std::string{Channel::build},
                                         std::string{Channel::lsp},
                                         std::string{Channel::git},
                                         std::string{Channel::debugger},
                                         std::string{Channel::out},
                                         std::string{Channel::err}}};
    log.legacySink =
        addLogSink(std::move(filter),
                   [callback = std::move(callback)](const LogMessage &message) {
                       callback(legacyType(message), message.text);
                   });
}

void unsubscribeToLog() {
    auto &log = Log::instance();
    if (log.legacySink) {
        removeLogSink(log.legacySink);
        log.legacySink = 0;
    }
    if (log.originalOut) {
        std::cout.rdbuf(log.originalOut);
        log.originalOut = nullptr;
    }
    if (log.originalError) {
        std::cerr.rdbuf(log.originalError);
        log.originalError = nullptr;
    }
}
