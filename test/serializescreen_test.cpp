#include "core/outarchive.h"
#include "core/version.h"
#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "screen/deserializescreen.h"
#include "screen/hello.h"
#include "screen/serializescreen.h"
#include "syntax/palette.h"
#include <chrono>
#include <cstdlib>
#include <future>
#include <sstream>

using namespace std::literals;

struct Fixture {
    int subscription() {
        output->mock_unsubscribe_0.expectNum(1);
        output->mock_subscribe_1.expectNum(1);
        output->mock_subscribe_1.onCall(
            [this](IScreen::CallbackT f) { _callback = f; });
        // Every frame places the cursor and refreshes
        output->mock_cursor_2.nice();
        output->mock_refresh_0.nice();
        return 0;
    }

    void sendEvent(std::vector<Event> e) {
        _callback(std::move(e));
    }

    IScreen::CallbackT _callback;

    std::shared_ptr<MockScreen> output = std::make_shared<MockScreen>();
    int _sub = subscription(); // Just do it in right order
    std::shared_ptr<DeserializeScreen> ds =
        std::make_shared<DeserializeScreen>(output);
    SerializeScreen ss{ds};
};

TEST_SUIT_BEGIN(SerializeScreen)

    ;

TEST_CASE("draw(...) is sent at refresh()") {
    auto f = Fixture{};

    f.output->mock_draw_3.expectArgs(
        [](auto x, auto y, FStringView str) -> bool {
            return x == 10 && y == 20 && str == FString{"hello"} &&
                   str.front().f == 12;
        });
    f.output->mock_draw_3.expectNum(1);
    f.output->mock_refresh_0.expectNum(1);

    f.ss.draw(10, 20, FString{"hello", 12});
    f.ss.refresh();
}

TEST_CASE("nothing is sent before refresh()") {
    auto f = Fixture{};

    f.output->mock_draw_3.expectNum(0);
    f.output->mock_cursor_2.expectNum(0);
    f.output->mock_title_1.expectNum(0);

    f.ss.draw(0, 0, FString{"hello"});
    f.ss.cursor(1, 2);
    f.ss.title("hello");
}

TEST_CASE("a frame keeps formats, wide characters and empty cells") {
    auto f = Fixture{};

    auto row = FString{"a", 3};
    row += FString{"\xe5\x85\xa8", 4};  // 全, two columns
    row.emplace_back(Utf8Char{}).f = 4; // the cell after it, empty
    row += FString{"bc", 5};

    auto drawn = FString{};
    f.output->mock_draw_3.onCall(
        [&drawn](auto, auto, FStringView str) { drawn = FString{str}; });
    f.output->mock_draw_3.expectNum(1);

    f.ss.draw(0, 0, row);
    f.ss.refresh();

    ASSERT_EQ(drawn.size(), row.size());
    for (size_t i = 0; i < row.size(); ++i) {
        EXPECT(drawn.at(i).c == row.at(i).c);
        EXPECT_EQ(drawn.at(i).f, row.at(i).f);
    }
}

TEST_CASE("a cell that is not UTF-8 is sent as U+FFFD") {
    auto f = Fixture{};

    auto row = FString{"a"};
    row.emplace_back(Utf8Char{'\xff'});
    row += FString{"b"};

    auto drawn = FString{};
    f.output->mock_draw_3.onCall(
        [&drawn](auto, auto, FStringView str) { drawn = FString{str}; });

    f.ss.draw(0, 0, row);
    f.ss.refresh();

    EXPECT_EQ(std::string{drawn},
              "a\xef\xbf\xbd"
              "b");
}

TEST_CASE("clear()") {
    auto fixture = Fixture{};

    fixture.output->mock_clear_0.expectNum(1);
    fixture.ss.clear();
    fixture.ss.refresh();
}

TEST_CASE("refresh()") {
    auto fixture = Fixture{};

    fixture.output->mock_refresh_0.expectNum(1);
    fixture.ss.refresh();
}

TEST_CASE("a refresh with nothing new is not sent") {
    auto fixture = Fixture{};

    fixture.output->mock_refresh_0.expectNum(2);
    fixture.ss.cursor(1, 2);
    fixture.ss.refresh();
    fixture.ss.cursor(1, 2);
    fixture.ss.refresh();
    fixture.ss.cursor(1, 3);
    fixture.ss.refresh();
}

TEST_CASE("cursor(...)") {
    auto f = Fixture{};

    f.output->mock_cursor_2.expectArgs([](auto x, auto y) -> bool {
        return x == 10 && y == 20; //
    });
    f.output->mock_cursor_2.expectNum(1);

    f.ss.cursor(10, 20);
    f.ss.refresh();
}

TEST_CASE("title(...) is sent when it changes") {
    auto f = Fixture{};

    f.output->mock_title_1.expectArgs([](auto x) -> bool {
        return x == "hello"; //
    });
    f.output->mock_title_1.expectNum(1);

    f.ss.title("hello");
    f.ss.refresh();
    f.ss.title("hello");
    f.ss.refresh();
}

TEST_CASE("cursorStyle(...)") {
    auto f = Fixture{};

    f.output->mock_cursorStyle_1.expectArgs([](auto x) -> bool {
        return x == CursorStyle::Beam; //
    });
    f.output->mock_cursorStyle_1.expectNum(1);

    f.ss.cursorStyle(CursorStyle::Beam);
    f.ss.refresh();
    f.ss.cursorStyle(CursorStyle::Beam);
    f.ss.refresh();
}

TEST_CASE("palette(...)") {
    auto f = Fixture{};

    f.output->mock_palette_1.expectNum(1);

    auto palette = Palette{};
    f.ss.palette(palette);
}

TEST_CASE("clipboard(...)") {
    {
        auto f = Fixture{};

        f.output->mock_clipboardData_1.expectNum(1);
        f.output->mock_clipboardData_1.expectArgs([](auto x) -> bool {
            return x == "hello"; //
        });

        f.ss.clipboardData("hello");
    }
    {
        auto f = Fixture{};

        f.output->mock_clipboardData_0.expectNum(1);
        f.output->mock_clipboardData_0.onCall(
            []() -> std::string { return "hello2"; });

        EXPECT_EQ(f.ss.clipboardData(), "hello2");
    }
}

TEST_CASE("events from before the connection are sent when it connects") {
    auto output = std::make_shared<MockScreen>();
    output->mock_unsubscribe_0.nice();
    IScreen::CallbackT screenCallback;
    output->mock_subscribe_1.onCall(
        [&](IScreen::CallbackT f) { screenCallback = f; });
    auto ds = std::make_shared<DeserializeScreen>(output);

    // A terminal reports its size at once, before anyone listens
    screenCallback({ResizeEvent{80, 24}});

    auto received = std::vector<Event>{};
    auto ss = SerializeScreen{ds};
    ss.subscribe([&](auto &&list) { received = list; });

    ASSERT_EQ(received.size(), 1);
    auto resize = std::get_if<ResizeEvent>(&received.front());
    ASSERT(resize, "not a resize event");
    EXPECT_EQ(resize->width, 80);
}

TEST_CASE("a client that speaks another protocol says so and stops") {
    auto output = std::make_shared<MockScreen>();
    output->mock_subscribe_1.nice();
    output->mock_unsubscribe_0.nice();
    auto ds = DeserializeScreen{output};

    auto drawn = std::string{};
    auto draws = 0;
    output->mock_draw_3.nice();
    output->mock_draw_3.onCall([&](auto, auto, FStringView text) {
        drawn = std::string{FString{text}};
        ++draws;
    });
    output->mock_clear_0.nice();
    output->mock_refresh_0.expectNum(1);

    ds.write(R"({"method": "hello", "version": [0, 99, 0], "build": "x"})");
    EXPECT_NE(drawn.find("0.99.0+x"), std::string::npos);

    // Nothing after it is drawn
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        arch.set("method", std::string{"frame"});
        auto frame = ScreenFrame{};
        frame.rows.emplace_back(0, 0, FString{"hi"});
        arch("value", frame);
    }
    ds.write(ss.str());
    EXPECT_EQ(draws, 1);
}

TEST_CASE("a server takes a client of another step, not another minor") {
    struct Client : IConnection {
        CallbackT toServer;
        bool closed = false;
        void subscribe(CallbackT f) override {
            toServer = f;
        }
        void unsubscribe() override {}
        void close() override {
            closed = true;
        }
        void write(std::string_view) override {}
        void waitForClose() override {}

        void hello(int minor, int step) {
            toServer(R"({"method": "hello", "version": [)" +
                     std::to_string(meditVersion().major) + ", " +
                     std::to_string(minor) + ", " + std::to_string(step) +
                     R"(], "build": "x"})");
        }
        void key() {
            toServer(R"({"events": [{"event_type": 5, "event": )"
                     R"({"width": 10, "height": 5}}]})");
        }
    };
    const auto &version = meditVersion();
    {
        auto client = std::make_shared<Client>();
        auto ss = SerializeScreen{client};
        auto events = 0;
        ss.subscribe([&](auto &&) { ++events; });
        client->key(); // Before a hello: not handled
        EXPECT_EQ(events, 0);
        client->hello(version.minor, version.step + 1);
        client->key();
        EXPECT_EQ(events, 1);
        EXPECT_FALSE(client->closed);
    }
    {
        auto client = std::make_shared<Client>();
        auto ss = SerializeScreen{client};
        client->hello(version.minor + 1, 0);
        EXPECT_TRUE(client->closed);
    }
}

TEST_CASE("clipboardData() falls back to the last copy without an answer") {
    auto output = std::make_shared<MockScreen>();
    output->mock_subscribe_1.nice();
    output->mock_unsubscribe_0.nice();
    // A connection that never answers
    struct Silent : IConnection {
        CallbackT callback;
        void subscribe(CallbackT f) override {
            callback = f;
        }
        void unsubscribe() override {}
        void close() override {}
        void write(std::string_view) override {}
        void waitForClose() override {}
    };
    auto connection = std::make_shared<Silent>();
    auto ss = SerializeScreen{connection};
    ss.clipboardData("copied here");
    auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(ss.clipboardData(), "copied here");
    EXPECT_LT(std::chrono::steady_clock::now() - start,
              SerializeScreen::requestTimeout + std::chrono::seconds{1});

    // A message that can't be read does not throw out of the connection
    connection->callback("{ not json");
    connection->callback(R"({"events": [{"event_type": 1}]})");
}

TEST_CASE("who: a client without a form introduces itself") {
    auto f = Fixture{};
    auto name = std::string{};
    auto message = std::string{"unset"};
    f.ss.onIntroduce([&](std::string n, std::string m) {
        name = std::move(n);
        message = std::move(m);
    });
    f.ss.askWho();
    const auto *user = std::getenv("USER");
    const auto expected = std::string{user ? user : ""};
    EXPECT_EQ(name, expected);
    EXPECT_EQ(message, "");

    // With a form: what it gives
    f.ds->onWho([&] { f.ds->introduce("Anna", "here for the review"); });
    f.ss.askWho();
    EXPECT_EQ(name, "Anna");
    EXPECT_EQ(message, "here for the review");
}

TEST_CASE("text from a guest is shown as plain text, and not too much") {
    EXPECT_EQ(plainText("Anna\n\x1b[31m", 40), "Anna[31m");
    EXPECT_EQ(plainText("\xff\xfeok", 40), "ok"); // Not UTF-8: dropped
    EXPECT_EQ(plainText("åäö全角", 4), "åäö全");  // Characters, not bytes
}

TEST_CASE("key callback") {
    {
        auto f = Fixture{};

        bool wasCalled = false;
        auto cb = [&wasCalled](auto &&) { wasCalled = true; };
        f.ss.subscribe(cb);

        f.sendEvent({KeyEvent{}});

        EXPECT(wasCalled);
    }
    {
        auto f = Fixture{};

        bool wasCalled = false;
        auto cb = [&wasCalled](auto &&list) {
            wasCalled = true;
            if (list.empty()) {
                return;
            }
            auto p = std::get_if<PasteEvent>(&list.front());
            EXPECT(p);
            EXPECT_EQ(p->text, "hello there");
        };
        f.ss.subscribe(cb);

        f.sendEvent({PasteEvent{"hello there"}});

        EXPECT(wasCalled);
    }

    {
        auto f = Fixture{};

        bool wasCalled = false;
        auto cb = [&wasCalled](auto &&list) {
            wasCalled = true;
            if (list.empty()) {
                return;
            }
            auto p = std::get_if<ResizeEvent>(&list.front());
            EXPECT(p);
            EXPECT_EQ(p->width, 100);
            EXPECT_EQ(p->height, 120);
        };
        f.ss.subscribe(cb);

        f.sendEvent({ResizeEvent{100, 120}});

        EXPECT(wasCalled);
    }
}
TEST_SUIT_END
