#pragma once

#include "keys/ikeysink.h"
#include "text/fstring.h"
#include "views/scrollview.h"
#include <any>
#include <functional>
#include <vector>

class ListView : public ScrollView, public IKeySink {
    struct ListItem;
    std::vector<ListItem> _lines;
    std::function<void(std::string, size_t, const std::any)> _callback;
    size_t _current = 0;

public:
    ListView(const ListView &) = delete;
    ListView(ListView &&) = delete;
    ListView &operator=(const ListView &) = delete;
    ListView &operator=(ListView &&) = delete;

    ListView(IView *parent);
    ~ListView() override;

    void addLine(FString text, std::any dataContent = {});
    void clear();

    //! What function to call when list item is selected
    void callback(
        std::function<void(const std::string, size_t, const std::any)> f) {
        _callback = std::move(f);
    }

    //! @see IView
    void draw(IScreen &) override;

    /// The widest of the rows shown (draw makes the view as wide)
    size_t shownWidth() const;

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

    //! @see IKeySink
    void updateCursor(IScreen &screen) const override;

    void fitCursor();

    void current(size_t value);

    bool isEmpty() {
        return _lines.empty();
    }

    size_t current() const {
        return _current;
    }

    /// A click on a row chooses it, as Enter does.
    bool mouseDown(int x, int y) override;
};
