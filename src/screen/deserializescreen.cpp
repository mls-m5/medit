#include "deserializescreen.h"
#include "core/inarchive.h"
#include "core/meditlog.h"
#include "core/outarchive.h"
#include "core/profiler.h"
#include "core/version.h"
#include "screen/cursorstyle.h"
#include "screen/hello.h"
#include "screen/screenframe.h"
#include "syntax/palette.h"
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string_view>
#include <thread>

DeserializeScreen::DeserializeScreen(std::shared_ptr<IScreen> screen)
    : _screen{screen} {
    // First, before any event: this client's version
    auto ss = std::ostringstream{};
    {
        auto arch = OutArchive{ss};
        writeHello(arch, meditVersion());
    }
    send(ss.str());
    _screen->subscribe(
        [this](IScreen::EventListT list) { screenCallback(std::move(list)); });
}

void DeserializeScreen::subscribe(
    std::function<void(std::string_view)> callback) {
    _callback = callback;
    // What the screen sent before there was a connection, like its size
    if (_callback) {
        for (std::string_view item : _unhandledQueue) {
            _callback(item);
        }
        _unhandledQueue.clear();
    }
}

void DeserializeScreen::close() {
    _screen->unsubscribe();
    _screen.reset();
}

void DeserializeScreen::write(std::string_view data) {
    PROFILE_FUNCTION();
    if (_incompatible) {
        return;
    }
    try {
        handle(data);
    }
    catch (const std::exception &e) {
        log(Channel::server, LogLevel::warning)
            << "a message from the server can't be read: " << e.what();
    }
}

void DeserializeScreen::unsubscribe() {
    PROFILE_FUNCTION();
    _callback = {};
}

void DeserializeScreen::handle(std::string_view str) {
    PROFILE_FUNCTION();
    auto ss = std::istringstream{std::string{str}};
    auto arch = InArchive{ss};

    long id = 0;

    arch("id", id);

    auto method = arch.get<std::string>("method");

    if (method == "hello") {
        auto version = readHello(arch);
        if (version && version->compatible(meditVersion())) {
            _greeted = true;
            return;
        }
        // Nothing else this side would understand: said on the screen.
        _incompatible = true;
        _screen->clear();
        _screen->draw(
            0,
            0,
            FString{"medit: the server is medit " +
                    (version ? version->text() : std::string{"(unknown)"}) +
                    ", this is " + meditVersion().text() +
                    ". Use the same major.minor on both."});
        _screen->refresh();
        return;
    }
    if (!_greeted) {
        return; // Nothing before the server's hello
    }

    if (method == "who") {
        if (_who) {
            _who();
        }
        else {
            const auto *user = std::getenv("USER");
            introduce(user ? user : "", "");
        }
        return;
    }

    if (method == "frame") {
        arch.get<ScreenFrame>("value").apply(*_screen);
        return;
    }

    if (method == "palette") {
        _screen->palette(arch.get<Palette>("value"));
        return;
    }

    if (method == "set/clipboard") {
        _screen->clipboardData(arch.get<std::string>("value"));
    }

    if (method == "get/clipboard") {
        auto oss = std::ostringstream{};
        {
            auto oarch = OutArchive{oss};

            oarch.set("id", id);
            oarch.set("value", _screen->clipboardData());
        }
        send(oss.str());
        return;
    }
}

void DeserializeScreen::introduce(std::string name, std::string message) {
    auto oss = std::ostringstream{};
    {
        auto oarch = OutArchive{oss};
        oarch.set("method", std::string{"introduce"});
        oarch.set("name", std::move(name));
        oarch.set("message", std::move(message));
    }
    send(oss.str());
}

void DeserializeScreen::send(std::string_view str) {
    PROFILE_FUNCTION();
    //    auto ss = std::stringstream{};
    //    ss << data;
    if (!_callback) {
        _unhandledQueue.push_back(std::string{str});
    }
    else {
        for (std::string_view item : _unhandledQueue) {
            _callback(item);
        }
        _unhandledQueue.clear();
        _callback(str);
    }
}

void DeserializeScreen::screenCallback(IScreen::EventListT list) {
    PROFILE_FUNCTION();

    auto ss = std::ostringstream{};
    {
        auto oarch = OutArchive{ss};
        oarch("events", list);
    }
    send(ss.str());
}
