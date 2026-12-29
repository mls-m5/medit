#pragma once

#include "completion/icompletionsource.h"
#include "core/plugins.h"
#include "icompletionsource.h"
#include "meditfwd.h"
#include <memory>
#include <string>

class AutoComplete {
    std::vector<std::shared_ptr<ICompletionSource>> _sources;

public:
    using CompletionList = ICompletionSource::CompletionList;

    AutoComplete(const AutoComplete &) = delete;
    AutoComplete(AutoComplete &&) = delete;
    AutoComplete &operator=(const AutoComplete &) = delete;
    AutoComplete &operator=(AutoComplete &&) = delete;

    AutoComplete(Plugins::ListT<ICompletionSource>);
    ~AutoComplete();

    CompletionList getMatching(std::string beginning);

    void populate(std::shared_ptr<IEnvironment>,
                  std::function<void()> callback);

    /// The items to match, as populate's source would give them
    void items(CompletionList list) {
        _items = std::move(list);
    }

private:
    CompletionList _items;
};
