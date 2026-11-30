#include "mls-unit-test/unittest.h"
#include "remote/tcpconnection.h"
#include "remote/tcpserver.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

TEST_SUIT_BEGIN(TcpConnection)

TEST_CASE("a message that comes before anyone listens is kept for them") {
    // The other side's hello comes at once, and the side receiving it
    // subscribes a little later (main makes the user on the GUI thread).
    auto mutex = std::mutex{};
    auto changed = std::condition_variable{};
    auto accepted = std::shared_ptr<IConnection>{};
    auto received = std::vector<std::string>{};

    auto server = TcpServer{"localhost", 23461};
    server.accept([&](std::shared_ptr<IConnection> connection) {
        auto lock = std::lock_guard{mutex};
        accepted = std::move(connection); // Not subscribed yet
        changed.notify_all();
    });

    auto client = TcpConnection::connect("localhost", 23461);
    client->write("hello");
    client->write("second");
    {
        auto lock = std::unique_lock{mutex};
        ASSERT_TRUE(changed.wait_for(lock, std::chrono::seconds{5}, [&] {
            return accepted != nullptr;
        }));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{200});

    accepted->subscribe([&](std::string_view text) {
        auto lock = std::lock_guard{mutex};
        received.emplace_back(text);
        changed.notify_all();
    });
    {
        auto lock = std::unique_lock{mutex};
        changed.wait_for(lock, std::chrono::seconds{5}, [&] {
            return received.size() >= 2;
        });
    }
    ASSERT_EQ(received.size(), 2u);
    EXPECT_EQ(received.at(0), "hello");
    EXPECT_EQ(received.at(1), "second");
    accepted->close();
    client->close();
}

TEST_SUIT_END
