#include "views/quicklistcontrol.h"
#include "screen/iscreen.h"
#include "syntax/palette.h"
#include "views/quicklist.h"

QuickListControl::QuickListControl(std::shared_ptr<QuickList> list)
    : View{nullptr}
    , _list{std::move(list)} {}

void QuickListControl::onResize(size_t, size_t) {
    place();
}

void QuickListControl::place() {
    const auto now = Placed{x(), y(), width(), height()};
    if (_isPlaced && now == _placed) {
        return;
    }
    _placed = now;
    _isPlaced = true;
    auto &list = *_list;
    list.x(x());
    list.y(y());
    list.width(width());
    list.height(height() ? 1 : 0);
    auto &rows = list.list();
    rows.x(x());
    rows.y(y() + 2);
    rows.width(width());
    rows.height(height() > 2 ? height() - 2 : 0);
    if (list.visible()) {
        list.maxRowWidth(width());
        list.filter();
    }
}

void QuickListControl::draw(IScreen &screen) {
    if (width() == 0 || height() == 0) {
        return;
    }
    place(); // The popup may have moved without a resize.
    _list->draw(screen);
    if (height() > 1) {
        auto line = std::string{};
        for (size_t i = 0; i < width(); ++i) {
            line += "─";
        }
        screen.draw(x(), y() + 1, FString{line, Palette::lineNumbers});
    }
}

bool QuickListControl::keyPress(std::shared_ptr<IEnvironment> env) {
    _list->keyPress(env);
    return true; // Escape too: the list cancels on it.
}

void QuickListControl::updateCursor(IScreen &screen) const {
    _list->updateCursor(screen);
}

Editor *QuickListControl::currentEditor() {
    return _list.get();
}
