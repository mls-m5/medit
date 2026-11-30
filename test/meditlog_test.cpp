#include "core/meditlog.h"
#include "mls-unit-test/unittest.h"
#include <string>
#include <vector>

namespace meditlog_test {

/// A sink that keeps what it gets, removed when it goes
struct Kept {
    std::vector<LogMessage> messages;
    size_t id = 0;

    explicit Kept(LogFilter filter) {
        id = addLogSink(std::move(filter), [this](const LogMessage &message) {
            messages.push_back(message);
        });
    }
    ~Kept() {
        removeLogSink(id);
    }
    Kept(const Kept &) = delete;
    Kept &operator=(const Kept &) = delete;
};

} // namespace meditlog_test

TEST_SUIT_BEGIN(MeditLog)

TEST_CASE("log(channel) << ... is one message, sent at the end") {
    auto kept = meditlog_test::Kept{{.channels = {"test-a"}}};
    log("test-a") << "user " << 3 << " connected";
    ASSERT_EQ(kept.messages.size(), 1u);
    EXPECT_EQ(kept.messages.front().text, "user 3 connected");
    EXPECT_EQ(kept.messages.front().channel, "test-a");
    EXPECT(kept.messages.front().level == LogLevel::info);
}

TEST_CASE("sinks get the channels and levels they ask for") {
    auto server = meditlog_test::Kept{{.channels = {"test-b"}}};
    auto errors = meditlog_test::Kept{
        {.channels = {"test-b", "test-c"}, .lowest = LogLevel::error}};
    log("test-b") << "joined";
    log("test-c", LogLevel::warning) << "slow";
    log("test-c", LogLevel::error) << "broken";
    EXPECT_EQ(server.messages.size(), 1u);
    ASSERT_EQ(errors.messages.size(), 1u);
    EXPECT_EQ(errors.messages.front().text, "broken");
}

TEST_CASE("a message for one user reaches only that user's sinks") {
    auto anna = meditlog_test::Kept{{.channels = {"test-d"}, .user = 1}};
    auto bo = meditlog_test::Kept{{.channels = {"test-d"}, .user = 2}};
    log("test-d").user(1) << "saved";
    log("test-d") << "for everyone";
    EXPECT_EQ(anna.messages.size(), 2u);
    ASSERT_EQ(bo.messages.size(), 1u);
    EXPECT_EQ(bo.messages.front().text, "for everyone");
}

TEST_CASE("a sink may log without a deadlock") {
    auto echoed = meditlog_test::Kept{{.channels = {"test-f"}}};
    auto id = addLogSink({.channels = {"test-e"}}, [](const LogMessage &m) {
        log("test-f") << "echo: " << m.text;
    });
    log("test-e") << "hello";
    removeLogSink(id);
    ASSERT_EQ(echoed.messages.size(), 1u);
    EXPECT_EQ(echoed.messages.front().text, "echo: hello");
}

TEST_CASE("the first interface goes to the editor and status channels") {
    auto kept =
        meditlog_test::Kept{{.channels = {std::string{Channel::editor},
                                          std::string{Channel::status}}}};
    logError("can't ", "save");
    logStatusMessage("two\nlines");
    ASSERT_EQ(kept.messages.size(), 2u);
    EXPECT_EQ(kept.messages.at(0).channel, Channel::editor);
    EXPECT(kept.messages.at(0).level == LogLevel::error);
    EXPECT_EQ(kept.messages.at(1).channel, Channel::status);
    EXPECT_EQ(kept.messages.at(1).text, "two lines");
}

TEST_SUIT_END
