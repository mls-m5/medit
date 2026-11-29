#include "files/runtargets.h"
#include "core/icommandrunner.h"
#include "core/ijobqueue.h"
#include <algorithm>

RunTargets::RunTargets(ICommandRunner &runner,
                       IJobQueue &jobQueue,
                       IJobQueue &guiQueue)
    : _runner{runner}
    , _jobQueue{jobQueue}
    , _guiQueue{guiQueue} {}

RunTargets::~RunTargets() = default;

void RunTargets::refresh(std::filesystem::path buildDir,
                         std::string buildType) {
    _tv();
    const auto generation = ++_generation;
    // The job uses no member: this may be gone when it runs.
    _jobQueue.addTask([this,
                       runner = &_runner,
                       gui = &_guiQueue,
                       alive = std::weak_ptr{_alive},
                       generation,
                       buildDir = std::move(buildDir),
                       buildType = std::move(buildType)] {
        auto error = std::string{};
        auto code = std::error_code{};
        auto executables = std::vector<RunTarget>{};
        auto tests = std::vector<RunTarget>{};
        if (!buildDir.empty() &&
            std::filesystem::exists(buildDir / "CMakeCache.txt", code)) {
            writeCMakeQuery(buildDir);
            executables = readCMakeTargets(buildDir, buildType, error);
            auto result = runner->run({{"ctest",
                                        "--test-dir",
                                        buildDir.string(),
                                        "--show-only=json-v1"},
                                       buildDir});
            if (result.exitCode == 0) {
                auto testError = std::string{};
                tests = parseCTestJson(result.output, testError);
            }
        }
        else {
            error =
                "Not built yet: no " + (buildDir / "CMakeCache.txt").string();
        }
        gui->addTask([this,
                      alive,
                      generation,
                      error = std::move(error),
                      executables = std::move(executables),
                      tests = std::move(tests)]() mutable {
            if (alive.expired() || generation != _generation) {
                return;
            }
            const auto changed = _tests != tests ||
                                 _executables != executables || _error != error;
            _tests = std::move(tests);
            _executables = std::move(executables);
            _error = std::move(error);
            if (changed) {
                // A test may have changed its suites.
                _suites.clear();
                _listed.clear();
                _listing.clear();
                combine();
                notify();
            }
        });
    });
}

const RunTarget *RunTargets::find(const std::string &id) const {
    _tv();
    for (auto &target : _targets) {
        if (target.id == id) {
            return &target;
        }
    }
    return nullptr;
}

void RunTargets::listSuites(const std::string &id) {
    _tv();
    if (_listing.count(id) || _listed.count(id)) {
        return;
    }
    const RunTarget *test = nullptr;
    for (auto &t : _tests) {
        if (t.id == id) {
            test = &t;
        }
    }
    if (!test) {
        return;
    }
    _listing.insert(id);
    auto command = test->command;
    command.push_back("-l");
    _jobQueue.addTask([this,
                       runner = &_runner,
                       gui = &_guiQueue,
                       alive = std::weak_ptr{_alive},
                       generation = _generation,
                       test = *test,
                       command = Command{command, test->workingDirectory}] {
        auto result = runner->run(command);
        auto suites = result.exitCode == 0
                          ? parseMlsUnitTestList(result.output, test)
                          : std::vector<RunTarget>{};
        gui->addTask([this, alive, generation, id = test.id, suites]() mutable {
            if (alive.expired() || generation != _generation) {
                return;
            }
            _listing.erase(id);
            _listed.insert(id);
            _suites[id] = std::move(suites);
            combine();
            notify();
        });
    });
}

void RunTargets::combine() {
    _targets.clear();
    for (auto &test : _tests) {
        _targets.push_back(test);
        if (auto it = _suites.find(test.id); it != _suites.end()) {
            _targets.insert(
                _targets.end(), it->second.begin(), it->second.end());
        }
    }
    for (auto &executable : _executables) {
        // Shown once: as the test that runs it.
        const auto isTest = std::any_of(
            _tests.begin(), _tests.end(), [&](const RunTarget &test) {
                return test.command.size() == 1 &&
                       test.command.front() == executable.command.front();
            });
        if (isTest) {
            // Keep its sources for the test.
            for (auto &target : _targets) {
                if (target.kind != RunTarget::Executable &&
                    target.command.front() == executable.command.front()) {
                    target.sources = executable.sources;
                }
            }
            continue;
        }
        _targets.push_back(executable);
    }
}

std::shared_ptr<void> RunTargets::subscribe(std::function<void()> callback) {
    _tv();
    auto handle = std::make_shared<std::function<void()>>(std::move(callback));
    _subscribers.push_back(handle);
    return handle;
}

void RunTargets::notify() {
    auto subscribers = _subscribers;
    for (auto &weak : subscribers) {
        if (auto f = weak.lock()) {
            (*f)();
        }
    }
    _subscribers.erase(std::remove_if(_subscribers.begin(),
                                      _subscribers.end(),
                                      [](auto &w) { return w.expired(); }),
                       _subscribers.end());
}
