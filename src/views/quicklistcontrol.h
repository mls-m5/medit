#pragma once

#include "views/icontrol.h"
#include "views/view.h"
#include <memory>

class QuickList;

/// A quick list (the command palette, the file locator) in a popup: the
/// search line at the top, a line, and the list below it, as wide as the
/// popup. The keys go to the list, which calls its callback on Enter and
/// Escape (see QuickList::callback).
class QuickListControl : public View, public IControl {
public:
    explicit QuickListControl(std::shared_ptr<QuickList> list);

    QuickList &list() {
        return *_list;
    }

    //! @see IView
    void draw(IScreen &) override;
    void onResize(size_t, size_t) override;

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;
    /// A click on a row of the list chooses it.
    bool mouseDown(int x, int y) override {
        _list->list().mouseDown(x, y);
        return true;
    }

    //! @see IControl: what is typed goes to the search line.
    Editor *currentEditor() override;

private:
    /// Places the search line and the list in the control. Only when the
    /// control moved or changed size: the list is filtered again then, which
    /// would lose the chosen row.
    void place();

    std::shared_ptr<QuickList> _list;
    /// Where the control was at the last place(): x, y, width, height.
    struct Placed {
        size_t x = 0, y = 0, width = 0, height = 0;
        bool operator==(const Placed &) const = default;
    };
    Placed _placed;
    bool _isPlaced = false;
};
