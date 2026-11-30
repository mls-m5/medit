#pragma once

#include "keys/event.h"
#include "keys/ikeysink.h"
#include "views/scrollview.h"
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// A snapshot of registered project files; no filesystem work while drawing.
class SideBar : public ScrollView, public IKeySink {
public:
    using Path = std::filesystem::path;
    struct Entry {
        Path path;
        bool directory;
        size_t depth;
    };

    explicit SideBar(IView *parent)
        : ScrollView{parent} {}

    /// `status` is the Git status ("XY") of files, shown as one letter at the
    /// start of their row; the column is only there when it is not empty.
    void files(Path root,
               const std::vector<Path> &paths,
               std::map<Path, std::string> status = {});
    /// The heading above the tree.
    void title(std::string title) {
        _title = std::move(title);
    }
    const std::string &title() const {
        return _title;
    }
    /// A one-character button at the right end of the heading (marked when
    /// `active`); `onClick` runs when it is clicked.
    void titleButton(std::string text,
                     bool active,
                     std::function<void()> onClick) {
        _titleButton = std::move(text);
        _titleButtonActive = active;
        _onTitleButton = std::move(onClick);
    }
    /// Folders marked v and > instead of ▾ and ▸ ("signs": "ascii"), for
    /// fonts and terminals without those.
    void asciiSigns(bool value) {
        _asciiSigns = value;
    }
    void onOpen(std::function<void(const Path &)> callback) {
        _onOpen = std::move(callback);
    }
    const auto &entries() const {
        return _entries;
    }
    size_t current() const {
        return _current;
    }
    bool expanded(const Path &path) const {
        return _expanded.contains(path);
    }
    bool handleKey(KeyEvent key);
    bool keyPress(std::shared_ptr<IEnvironment> env) override;
    // Window coordinates inside the panel, excluding its divider column.
    bool contains(int x, int y) const;
    bool mouseDown(int x, int y) override;
    /// A click on the divider, which is also the scroll indicator: scrolls to
    /// that part of the tree.
    void dividerClicked(int y);
    /// The mouse wheel: scrolls `lines` rows up (positive) or down; the
    /// selection stays.
    void scrollLines(int lines);
    void draw(IScreen &screen) override;
    void updateCursor(IScreen &screen) const override;
    void onResize(size_t, size_t) override;

private:
    struct Node {
        Path path;
        bool directory = true;
        std::map<Path, Node> children;
    };
    Node _root;
    std::string _title = " Project";
    std::map<Path, std::string> _status;
    std::set<Path> _directories;
    std::set<Path> _expanded;
    std::vector<Entry> _entries;
    size_t _current = 0;
    bool _asciiSigns = false;
    std::string _titleButton;
    bool _titleButtonActive = false;
    std::function<void()> _onTitleButton;
    /// The heading's button's column, from the tree's left edge.
    size_t titleButtonColumn() const {
        return width() > 3 ? width() - 3 : 0;
    }
    std::function<void(const Path &)> _onOpen;

    void appendVisible(const Node &node, size_t depth);
    void rebuildVisible(Path selection);
    void select(size_t index);
    void activate();
    /// Whether entry row `row` (0 below the title) is part of the thumb.
    bool isThumb(size_t row) const;
    /// Rows for entries (below the title).
    size_t entryRows() const {
        return height() > 1 ? height() - 1 : 0;
    }
};
