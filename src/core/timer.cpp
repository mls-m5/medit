#include "core/timer.h"
#include "core/profiler.h"
#include "core/threadname.h"
#include <algorithm>
#include <thread>

Timer::~Timer() {
    stop();
    if (_thread.joinable()) {
        _thread.join();
    }
}

size_t Timer::setTimeout(Timer::DurationT duration, std::function<void()> f) {
    auto ref = size_t{};
    {
        auto lock = std::scoped_lock{_mutex};
        if (!_isRunning) {
            return 0;
        }
        ++_changes;

        auto time = std::chrono::system_clock::now() + duration;

        // Insert in order
        ref = ++nextRef;
        auto trigger = Trigger{time, f, ref};
        auto it = std::upper_bound(_triggers.begin(), _triggers.end(), trigger);
        _triggers.insert(it, std::move(trigger));
    }
    _cv.notify_one();
    return ref;
}

void Timer::cancel(size_t ref) {
    if (ref == 0) {
        return;
    }
    {
        auto lock = std::scoped_lock{_mutex};

        _triggers.erase(std::remove_if(_triggers.begin(),
                                       _triggers.end(),
                                       [ref](auto &t) { return ref == t.ref; }),
                        _triggers.end());
        ++_changes;
    }
    _cv.notify_one();
}

void Timer::stop() {
    auto lock = std::scoped_lock{_mutex};

    _triggers.clear();
    _isRunning = false;
    ++_changes;
    _cv.notify_one();
}

void Timer::loop() {
    setThreadName("timer");
    auto lock = std::unique_lock{_mutex};
    while (_isRunning) {
        // The triggers that are due, without the lock: a callback may set
        // a new timeout.
        while (!_triggers.empty() &&
               _triggers.front().time <= std::chrono::system_clock::now()) {
            auto duration = ProfileDuration{"Timer-task"};
            auto next = std::move(_triggers.front());
            _triggers.erase(_triggers.begin());
            lock.unlock();
            next.f();
            lock.lock();
        }
        if (!_isRunning) {
            break;
        }
        // Until the next trigger, a new one (maybe earlier) or stop(). With
        // a condition: a notify that came before the wait is not missed.
        const auto changed = _changes;
        auto woken = [&] { return !_isRunning || _changes != changed; };
        if (_triggers.empty()) {
            _cv.wait(lock, woken);
        }
        else {
            // A copy: wait_until reads the time again after the lock was
            // let go, when a setTimeout may have moved the vector.
            const auto next = _triggers.front().time;
            _cv.wait_until(lock, next, woken);
        }
    }
}

void Timer::start() {
    // Before the thread runs: a stop() right after start() must stop it.
    {
        auto lock = std::scoped_lock{_mutex};
        _isRunning = true;
    }
    _thread = std::thread([this] { loop(); });
}
