#ifdef __EMSCRIPTEN__
#include "jsjobqueue.h"
#include <emscripten.h>
#include <emscripten/html5.h>

namespace {

EMSCRIPTEN_KEEPALIVE
void work(void *data) {
    auto queue = static_cast<JsJobQueue *>(data);

    queue->work(false);
}

} // namespace

void JsJobQueue::addTask(std::function<void()> task) {
    _tasks.push_back(std::move(task));
    if (!_isWaiting) {
        _isWaiting = true;
        emscripten_set_timeout(::work, 0, this);
    }
}

void JsJobQueue::work(bool, std::function<void()> afterWork) {
    // Tasks added meanwhile run too; each is taken off before it runs.
    while (!_tasks.empty()) {
        auto task = std::move(_tasks.front());
        _tasks.pop_front();
        task();
    }
    _isWaiting = false;
    if (afterWork) {
        afterWork();
    }
}

void JsJobQueue::start() {
    _isRunning = false;
}

void JsJobQueue::stop() {
    // Just wait
}

#endif // __EMSCRIPTEN__
