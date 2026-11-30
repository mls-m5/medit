#pragma once

#include "iconnection.h"
#include "iscreen.h"
#include <memory>
#include <string_view>
#include <vector>

class DeserializeScreen : public IConnection {
public:
    DeserializeScreen(std::shared_ptr<IScreen> screen);

    DeserializeScreen() = delete;
    DeserializeScreen(const DeserializeScreen &) = delete;
    DeserializeScreen(DeserializeScreen &&) = delete;
    DeserializeScreen &operator=(const DeserializeScreen &) = delete;
    DeserializeScreen &operator=(DeserializeScreen &&) = delete;
    ~DeserializeScreen() override = default;

    // IConnection interface
    void subscribe(std::function<void(std::string_view)> callback) override;
    void close() override;
    void write(std::string_view data) override;
    void unsubscribe() override;
    void waitForClose() override {}

    /// What the server's "who" (asking to be let in) does; without one the
    /// client introduces itself with the system's user name at once
    void onWho(std::function<void()> f) {
        _who = std::move(f);
    }
    /// Tells the server who this is (the answer to "who")
    void introduce(std::string name, std::string message);

private:
    void handle(std::string_view);

    //! Outgoing data from this class
    void send(std::string_view);

    void screenCallback(IScreen::EventListT list);

    std::shared_ptr<IScreen> _screen;
    std::function<void(std::string_view)> _callback;
    std::vector<std::string> _unhandledQueue;
    /// The server speaks another protocol: a message is shown, and nothing
    /// more is handled.
    bool _incompatible = false;
    /// The server said hello with a version that can talk to this one
    bool _greeted = false;
    std::function<void()> _who;
};
