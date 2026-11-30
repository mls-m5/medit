#include "core/timer.h"
#include "mls-unit-test/unittest.h"
#include <atomic>
#include <chrono>
#include <thread>

TEST_SUIT_BEGIN(Timer)

TEST_CASE("a timer stopped right after it starts does not hang") {
    // The thread used to mark itself running when it got going, after a
    // stop() that came first, and then waited forever.
    for (int i = 0; i < 300; ++i) {
        auto timer = Timer{};
        timer.start();
        timer.stop();
    } // The destructor joins.
    EXPECT_TRUE(true);
}

TEST_CASE(
    "timeouts run in order, cancelled ones not, new ones from callbacks") {
    using namespace std::chrono_literals;
    auto timer = Timer{};
    timer.start();
    auto order = std::atomic<int>{0};
    auto first = std::atomic<int>{-1};
    auto second = std::atomic<int>{-1};
    auto chained = std::atomic<bool>{false};
    auto cancelled = std::atomic<bool>{false};
    timer.setTimeout(40ms, [&] { second = order++; });
    timer.setTimeout(10ms, [&] {
        first = order++;
        timer.setTimeout(10ms, [&] { chained = true; });
    });
    const auto ref = timer.setTimeout(20ms, [&] { cancelled = true; });
    timer.cancel(ref);
    for (int i = 0; i < 200 && (second < 0 || !chained); ++i) {
        std::this_thread::sleep_for(5ms);
    }
    EXPECT_EQ(first.load(), 0);
    EXPECT_EQ(second.load(), 1);
    EXPECT_TRUE(chained.load());
    EXPECT_FALSE(cancelled.load());
    timer.stop();
    EXPECT_EQ(timer.setTimeout(1ms, [] {}), 0u); // Stopped: not set
}

TEST_CASE("timeouts added while the timer waits for an earlier one") {
    // The timer waited until a time it read through a reference into its
    // list; adding timeouts moved the list (a use after free).
    using namespace std::chrono_literals;
    auto timer = Timer{};
    timer.start();
    auto ran = std::atomic<int>{0};
    timer.setTimeout(20ms, [&] { ++ran; });
    for (int i = 0; i < 2000; ++i) {
        timer.setTimeout(std::chrono::milliseconds{30 + i % 7}, [&] { ++ran; });
    }
    for (int i = 0; i < 400 && ran < 2001; ++i) {
        std::this_thread::sleep_for(5ms);
    }
    EXPECT_EQ(ran.load(), 2001);
}

TEST_SUIT_END
