#pragma once

#include "iconnection.h"
#include "screen/iscreen.h"
#include "screen/screenframe.h"
#include <atomic>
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

    //! Set clipboard data on clients computer
    void clipboardData(std::string) override;

private:
    std::shared_ptr<IConnection> _connection;
    volatile std::atomic_long _currentRequest = 1;
    volatile std::atomic_long _receivedRequest = 0;

    void send(std::string_view str);
    std::string request(std::string_view method);

    //! Where the remote data enters this class
    void receive(std::string_view data);

    std::mutex _mutex;
    std::condition_variable _cv;

    std::string _receivedData;

    CallbackT _callback;
    /// Events that came before subscribe()
    std::vector<Event> _pendingEvents;

    ScreenFrame _frame;
    /// What the client has, sent again only when changed
    std::optional<std::string> _title;
    std::optional<CursorStyle> _cursorStyle;
    std::optional<std::pair<size_t, size_t>> _cursor;
};
