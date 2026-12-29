#include "completeview.h"
#include "keys/event.h"
#include "syntax/palette.h"
#include "text/cursorops.h"
#include "text/cursorrange.h"
#include "text/cursorrangeops.h"
#include "text/displaycolumns.h"
#include "views/editor.h"
#include "views/frame.h"
#include <algorithm>

namespace {

/// The colour of a kind in the completion list, as the highlighting colours
/// such names
FormatType kindFormat(const std::string &kind) {
    if (kind == "fn") {
        return Palette::identifier;
    }
    if (kind == "cls" || kind == "typ" || kind == "enm" || kind == "mod") {
        return Palette::type;
    }
    if (kind == "kw" || kind == "snp") {
        return Palette::statement;
    }
    if (kind == "con") {
        return Palette::constant;
    }
    return Palette::comment;
}

} // namespace

CompleteView::CompleteView(IView *parent,
                           Plugins::ListT<ICompletionSource> completion)
    : View{parent}
    , _list{parent}
    , _autoComplete(std::move(completion)) {
    _list.width(20);
    _list.height(20);
}

void CompleteView::triggerShow(std::shared_ptr<IEnvironment> env) {
    _list.visible(true);
    visible(true);

    _list.clear();

    _autoComplete.populate(env,
                           [env, this]() { updateCompletion(_currentText); });
}

void CompleteView::items(ICompletionSource::CompletionList list) {
    _autoComplete.items(std::move(list));
    updateCompletion(_currentText);
}

void CompleteView::updateCompletion(std::string str) {
    constexpr bool debug = true;

    _shown = _autoComplete.getMatching(str);
    auto selected = _list.current();
    _list.clear();
    // Columns: the kind (if the source gives them), the name, and the
    // detail dimmed after the longest name; at most as wide as the editor
    constexpr size_t maxNameColumns = 40;
    auto kinds = false;
    auto nameColumns = size_t{0};
    for (auto &item : _shown) {
        kinds = kinds || !item.kind.empty();
        nameColumns =
            std::max(nameColumns,
                     std::min(maxNameColumns, textColumns(FString{item.name})));
    }
    const auto maxColumns =
        _right > _left + 2 ? _right - _left - 2 : size_t{200};
    for (size_t i = 0; i < _shown.size(); ++i) {
        auto &item = _shown[i];
        auto row = FString{};
        if (kinds) {
            auto kind = item.kind;
            kind.resize(4, ' ');
            row += FString{kind, kindFormat(item.kind)};
        }
        auto name = visibleColumns(FString{item.name}, 0, nameColumns);
        row += name;
        if (!item.description.empty()) {
            row += FString{nameColumns - textColumns(name) + 2,
                           FChar{' ', Palette::standard}};
            auto description = item.description;
            description.format(Palette::comment);
            row += description;
        }
        _list.addLine(visibleColumns(row, 0, maxColumns), i);
    }

    if (debug) {
        if (_list.isEmpty()) {
            _list.addLine(str + " not found", "");
        }
    }

    _list.current(selected);
    place();
}

void CompleteView::place() {
    constexpr size_t maxRows = 20;
    const auto rows =
        std::max<size_t>(1, std::min(maxRows, _list.contentHeight()));
    // The rows beside the word's, for the list and its frame
    const auto below = _bottom > _wordY + 1 ? _bottom - _wordY - 1 : 0;
    const auto above = _wordY > _top ? _wordY - _top : 0;
    if (below >= rows + 2 || below >= above || above < 3) {
        _list.y(_wordY + 2);
        _list.height(std::min(rows, below > 2 ? below - 2 : 1));
    }
    else {
        const auto shown = std::min(rows, above - 2);
        _list.y(_wordY - shown - 1);
        _list.height(shown);
    }
}

void CompleteView::draw(IScreen &screen) {
    if (!_list.visible() || _list.isEmpty()) {
        return;
    }
    // The text under the word, the frame a column to its left; moved in
    // from the editor's edges
    const auto width = _list.shownWidth();
    auto x = std::max(_wordX, _left + 1);
    if (x + width + 1 > _right) {
        x = _right > _left + width + 1 ? _right - width - 1 : _left + 1;
    }
    _list.x(x);
    _list.draw(screen);
    const auto rows =
        std::min(_list.height(), _list.contentHeight() - _list.yScroll());
    drawFrame(screen, x - 1, _list.y() - 1, width + 2, rows + 2, _asciiFrame);
}

bool CompleteView::keyPress(std::shared_ptr<IEnvironment> env) {
    if (env->key().key == Key::Text || env->key().key == Key::Backspace ||
        env->key().key == Key::Delete) {
        setCursor(env->editor().cursor(), env->editor());
    }
    return _list.keyPress(env);
}

void CompleteView::callback(
    std::function<void(CompleteView::CompletionResult)> f) {
    _list.callback([f, this](auto &&, auto &&index, auto &&value) {
        if (index != static_cast<size_t>(-1)) {
            try {
                const auto shown = std::any_cast<size_t>(value);
                if (shown >= _shown.size()) {
                    f({"", ""});
                    visible(false);
                    _list.visible(false);
                    return;
                }
                const auto &item = _shown[shown];
                const auto &str = item.edit.text;
                if (item.edit.range || !item.additionalEdits.empty()) {
                    f({.value = str, .postfix = "", .item = item});
                }
                else if (str.starts_with(_currentText)) {
                    f({str.substr(_currentText.size()), ""});
                }
                else {
                    // The word is replaced: count its characters
                    auto characters = size_t{0};
                    for (auto byte : _currentText) {
                        characters +=
                            (static_cast<unsigned char>(byte) & 0xC0) != 0x80;
                    }
                    f({str, "", characters});
                }
            }
            catch (std::bad_any_cast &e) {
                f({"", ""});
            }
        }
        else {
            f({"", ""});
        }
        visible(false);
        _list.visible(false);
    });
}

void CompleteView::setCursor(const Cursor cursor, const Editor &bufferView) {
    auto begin = autocompleteWordBegin(cursor);
    auto range = CursorRange{begin, cursor};
    currentText(content(range));

    auto screenPosition = bufferView.screenPositionFromCursor(begin);

    _wordX = screenPosition.x();
    _list.x(_wordX);
    _wordY = screenPosition.y();
    _top = bufferView.y();
    _bottom = _top + bufferView.height();
    _left = bufferView.x();
    _right = _left + bufferView.width();
    place();
}

void CompleteView::currentText(std::string str) {
    _currentText = std::move(str);
    if (visible()) {
        updateCompletion(_currentText);
    }
}

Cursor applyCompletion(const ICompletionSource::CompletionItem &item,
                       Cursor cursor) {
    auto &buffer = cursor.buffer();
    // The text: from its range's start to the cursor (the user may have
    // typed on since it was asked for), or at the cursor
    auto begin = cursor;
    if (item.edit.range) {
        const auto start = item.edit.range->begin;
        if (start.y() == cursor.y() && start.x() <= cursor.x()) {
            begin = Cursor{buffer, start.x(), start.y()};
        }
    }
    cursor = replace(CursorRange{begin, cursor}, FString{item.edit.text});

    // The additional edits (an #include at the top), from the last: they
    // are before the text, so the cursor moves down by the lines they add
    auto edits = item.additionalEdits;
    std::erase_if(edits, [](auto &edit) { return !edit.range; });
    std::stable_sort(edits.begin(), edits.end(), [](auto &a, auto &b) {
        return b.range->begin < a.range->begin;
    });
    for (auto &edit : edits) {
        if (!edit.range || edit.range->end.y() >= begin.y()) {
            continue; // Only on the lines before the text's, as servers
                      // give them
        }
        const auto lines = static_cast<long>(buffer.lines().size());
        const auto x = cursor.x();
        const auto y = cursor.y();
        replace(
            CursorRange{
                Cursor{buffer, edit.range->begin.x(), edit.range->begin.y()},
                Cursor{buffer, edit.range->end.x(), edit.range->end.y()}},
            FString{edit.text});
        const auto added = static_cast<long>(buffer.lines().size()) - lines;
        cursor = Cursor{buffer, x, static_cast<size_t>(y + added)};
    }
    return cursor;
}
