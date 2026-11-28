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
    bool mouseDown(int, int) override {
        return true;
    }

    //! @see IControl: what is typed goes to the search line.
    Editor *currentEditor() override;

private:
    void place();

    std::shared_ptr<QuickList> _list;
};
