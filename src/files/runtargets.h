#pragma once

#include "core/threadvalidation.h"
#include "files/cmakemodel.h"
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class ICommandRunner;
class IJobQueue;

/// The tests and executables of a CMake build directory, read on the job
/// thread (see docs/cmake-integration-design.md). Used on the GUI thread.
class RunTargets {
public:
    RunTargets(ICommandRunner &runner,
               IJobQueue &jobQueue,
               IJobQueue &guiQueue);
    ~RunTargets();
    RunTargets(const RunTargets &) = delete;
    RunTargets &operator=(const RunTargets &) = delete;

    /// Reads the targets of `buildDir` again: the File API reply and
    /// `ctest --show-only=json-v1`. Writes the File API query if it is
    /// missing, for the next configure.
    void refresh(std::filesystem::path buildDir, std::string buildType);

    /// The tests, each followed by its suites and cases if listed (see
    /// listSuites), then the executables that are not tests.
    const std::vector<RunTarget> &targets() const {
        return _targets;
    }

    /// The target with `id`, or null.
    const RunTarget *find(const std::string &id) const;

    /// Why there are no targets, if there are none.
    const std::string &error() const {
        return _error;
    }

    /// Lists the suites and cases of the test `id` by running its program
    /// with `-l` (mls-unit-test), on the job thread; once per test and
    /// refresh. Calls the subscribers when they are there.
    void listSuites(const std::string &id);

    /// Whether listSuites(id) was asked for and is not finished.
    bool isListing(const std::string &id) const {
        return _listing.count(id) > 0;
    }
    bool isListed(const std::string &id) const {
        return _listed.count(id) > 0;
    }

    /// `callback` runs on the GUI thread when the targets changed. The
    /// subscription lasts as long as the returned handle.
    [[nodiscard]] std::shared_ptr<void> subscribe(
        std::function<void()> callback);

private:
    void notify();
    /// _targets from _tests, _executables and the listed suites.
    void combine();

    ICommandRunner &_runner;
    IJobQueue &_jobQueue;
    IJobQueue &_guiQueue;

    std::vector<RunTarget> _tests;
    std::vector<RunTarget> _executables;
    std::map<std::string, std::vector<RunTarget>> _suites; ///< By test id
    std::vector<RunTarget> _targets;
    std::string _error;
    std::set<std::string> _listing;
    std::set<std::string> _listed;
    /// Increases at each refresh, so that older results are dropped.
    size_t _generation = 0;

    std::vector<std::weak_ptr<std::function<void()>>> _subscribers;
    std::shared_ptr<int> _alive = std::make_shared<int>();
    ThreadValidation _tv{"core thread (gui thread)"};
};
