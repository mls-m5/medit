#pragma once

#include "iconnection.h"
#include "screen/iscreen.h"
#include "screen/screenframe.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

//! Screen used on server to serialize screen calls. What is drawn, the
//! cursor, its style and the title are kept until refresh(), which sends
//! them as one message (a ScreenFrame). Palettes and the clipboard are sent
//! at once.
class SerializeScreen : public IScreen {
public:
    static constexpr auto requestTimeout = std::chrono::seconds{1};

    SerializeScreen(std::shared_ptr<IConnection> connection);
    ~SerializeScreen() override;

    SerializeScreen() = delete;
    SerializeScreen(const SerializeScreen &) = delete;
    SerializeScreen(SerializeScreen &&) = delete;
    SerializeScreen &operator=(const SerializeScreen &) = delete;
    SerializeScreen &operator=(SerializeScreen &&) = delete;

    // IScreen interface
    void draw(size_t x, size_t y, FStringView str) override;
    void refresh() override;
    void clear() override;
    void cursor(size_t x, size_t y) override;
    void title(std::string title) override;
    void palette(const Palette &palette) override;
    size_t addStyle(const Color &foreground,
                    const Color &background,
                    size_t index) override;
    void cursorStyle(CursorStyle) override;

    /// see @IInput
    void subscribe(CallbackT f) override;
    /// see @IInput
    void unsubscribe() override;

    std::string clipboardData() override;

    /// Asks the client who it is ("who"); the answer goes to the callback
    /// given to onIntroduce, on the connection's thread: a name and a
    /// message, as the client gave them (see plainText)
    void askWho();
    void onIntroduce(
        std::function<void(std::string name, std::string message)> f);

    //! Set clipboard data on clients computer
    void clipboardData(std::string) override;

private:
    std::shared_ptr<IConnection> _connection;
    volatile std::atomic_long _currentRequest = 1;
    volatile std::atomic_long _receivedRequest = 0;

    void send(std::string_view str);
    /// Asks the client and waits for the answer, at most requestTimeout.
    std::optional<std::string> request(std::string_view method);

    //! Where the remote data enters this class
    void receive(std::string_view data);
    void handle(std::string_view data);

    std::mutex _mutex;
    std::condition_variable _cv;

    std::string _receivedData;

    std::mutex _callbackMutex;
    CallbackT _callback;               ///< Behind _callbackMutex
    std::vector<Event> _pendingEvents; ///< Before subscribe(); the same
    std::string _copied; ///< The last clipboardData(text), the fallback
    /// The client said hello with a version that can talk to this one;
    /// before that its messages are not handled. The network thread only.
    bool _greeted = false;
    std::function<void(std::string, std::string)>
        _introduced; ///< _callbackMutex

    ScreenFrame _frame;
    /// What the client has, sent again only when changed
    std::optional<std::string> _title;
    std::optional<CursorStyle> _cursorStyle;
    std::optional<std::pair<size_t, size_t>> _cursor;
};
