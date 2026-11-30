#include "mls-unit-test/unittest.h"
#include "text/buffer.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "text/history.h"
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace std::literals;

namespace history_test {

std::vector<HistoryKind> kinds(const History &history) {
    auto ret = std::vector<HistoryKind>{};
    for (auto &item : history.items()) {
        ret.push_back(item.kind);
    }
    return ret;
}

/// A buffer with `text` and no history yet
std::shared_ptr<Buffer> buffer(std::string text) {
    auto buffer = std::make_shared<Buffer>();
    buffer->text(text);
    buffer->history().clear();
    return buffer;
}

} // namespace history_test

TEST_SUIT_BEGIN(History)

TEST_CASE("simple undo") {
    auto testString1 = "hello there"s;
    auto testString2 = "wazzup?"s;

    auto buffer = Buffer{testString1};
    auto &history = buffer.history();

    buffer.text(testString2);

    history.undo();

    ASSERT_EQ(buffer.text(), testString1);

    history.redo();

    ASSERT_EQ(buffer.text(), testString2);
}

TEST_CASE("simple undo") {
    auto testString1 = "hello there"s;
    auto testString2 = "wazzup?"s;
    auto testString3 = "wazzupzz?"s;

    auto buffer = Buffer{testString1};
    auto &history = buffer.history();

    history.markMajor();

    buffer.text(testString2);

    history.markMajor();

    buffer.text(testString3);

    history.markMajor();

    history.undoMajor();

    ASSERT_EQ(buffer.text(), testString2);

    history.undoMajor();

    ASSERT_EQ(buffer.text(), testString1);

    history.redo();

    ASSERT_EQ(buffer.text(), testString2);

    history.undo();

    ASSERT_EQ(buffer.text(), testString1);
}

TEST_CASE("multi line undo") {
    auto testString1 = "apa\nbepa\ncepa\ndepa"s;

    auto buffer = Buffer{testString1};
    auto &history = buffer.history();

    history.markMajor();

    buffer.text("apa\nbe2pa\nc234epa\ndepa"s);

    history.markMajor();

    history.undoMajor();

    ASSERT_EQ(buffer.text(), testString1);
}

TEST_CASE("markers are recorded and passed over by undo and redo") {
    auto buffer = Buffer{"a"};
    auto &history = buffer.history();
    buffer.text("b"s);
    history.markMajor();
    history.event(HistoryKind::Save);
    buffer.text("c"s);
    history.markMajor();

    using K = HistoryKind;
    EXPECT_TRUE((history_test::kinds(history) ==
                 std::vector{K::Edit, K::Edit, K::Save, K::Edit}));

    history.undo();
    ASSERT_EQ(buffer.text(), "b");
    // The save happened after "b", so it is still there.
    EXPECT_TRUE((history_test::kinds(history) ==
                 std::vector{K::Edit, K::Edit, K::Save}));

    history.undo();
    ASSERT_EQ(buffer.text(), "a");
    // Undone together with the edit before it...
    EXPECT_TRUE((history_test::kinds(history) == std::vector{K::Edit}));

    history.redo();
    ASSERT_EQ(buffer.text(), "b");
    // ...and redone with it.
    EXPECT_TRUE((history_test::kinds(history) ==
                 std::vector{K::Edit, K::Edit, K::Save}));

    history.redo();
    ASSERT_EQ(buffer.text(), "c");
}

TEST_CASE("undoMajor stops at a major edit even after a marker") {
    auto buffer = Buffer{"a"};
    auto &history = buffer.history();
    buffer.text("b"s);
    history.markMajor();
    buffer.text("c"s);
    history.event(HistoryKind::Save);
    buffer.text("d"s);
    history.markMajor();

    history.undoMajor();
    ASSERT_EQ(buffer.text(), "b");
    // A marker is never marked major instead of the edit before it.
    history.event(HistoryKind::Save);
    history.markMajor();
    history.undoMajor();
    ASSERT_EQ(buffer.text(), "a");
}

TEST_CASE("edits can be tagged by what made them") {
    auto buffer = Buffer{"a"};
    auto &history = buffer.history();
    const auto revision = history.revision();
    buffer.text("b"s);
    buffer.text("c"s);
    history.tagSince(revision, HistoryKind::Reload);
    using K = HistoryKind;
    EXPECT_TRUE((history_test::kinds(history) ==
                 std::vector{K::Edit, K::Reload, K::Reload}));
}

TEST_CASE("each user undoes their own steps, not the others'") {
    auto buffer = history_test::buffer("one\ntwo\n");
    auto &history = buffer->history();
    {
        auto anna = History::AuthorScope{1};
        insert(Cursor{*buffer, 0, 0}, FString{"A "});
        history.markMajor();
    }
    {
        auto bo = History::AuthorScope{2};
        insert(Cursor{*buffer, 0, 1}, FString{"B "});
        history.markMajor();
    }
    EXPECT_EQ(buffer->text(), "A one\nB two\n");

    auto anna = History::AuthorScope{1};
    EXPECT(history.undoMajor() == UndoResult::Done);
    EXPECT_EQ(buffer->text(), "one\nB two\n"); // Bo's stays
    EXPECT(history.undoMajor() == UndoResult::Nothing);

    EXPECT(history.redoMajor() == UndoResult::Done);
    EXPECT_EQ(buffer->text(), "A one\nB two\n");
}

TEST_CASE("an undo that the others' edits overlap is refused") {
    auto buffer = history_test::buffer("x\n");
    auto &history = buffer->history();
    {
        auto anna = History::AuthorScope{1};
        insert(Cursor{*buffer, 0, 0}, FString{"hello "});
        history.markMajor();
    }
    {
        auto bo = History::AuthorScope{2};
        erase(CursorRange{*buffer, {3, 0}, {5, 0}}); // "lo" of hello
        history.markMajor();
    }
    const auto before = buffer->text();
    auto anna = History::AuthorScope{1};
    EXPECT(history.undoMajor() == UndoResult::Conflict);
    EXPECT_EQ(buffer->text(), before); // Nothing changed
}

TEST_CASE("one user's step stays one with others' edits in between") {
    // A vim insert: typed in pieces, ended by one markMajor
    auto buffer = history_test::buffer("abc\n");
    auto &history = buffer->history();
    {
        auto anna = History::AuthorScope{1};
        insert(Cursor{*buffer, 0, 0}, FString{"x"});
    }
    {
        auto bo = History::AuthorScope{2};
        insert(Cursor{*buffer, 4, 0}, FString{"!"});
        history.markMajor();
    }
    {
        auto anna = History::AuthorScope{1};
        insert(Cursor{*buffer, 1, 0}, FString{"y"});
        history.markMajor();
    }
    EXPECT_EQ(buffer->text(), "xyabc!\n");
    auto anna = History::AuthorScope{1};
    EXPECT(history.undoMajor() == UndoResult::Done);
    EXPECT_EQ(buffer->text(), "abc!\n");
}

TEST_CASE("alone, undo is as before, and a reload at the end goes first") {
    auto buffer = history_test::buffer("abc\n");
    auto &history = buffer->history();
    {
        auto anna = History::AuthorScope{1};
        insert(Cursor{*buffer, 0, 0}, FString{"x"});
        history.markMajor();
    }
    // A change from disk: nobody's
    insert(Cursor{*buffer, 0, 1}, FString{"from disk\n"});
    history.markMajor();

    auto anna = History::AuthorScope{1};
    EXPECT(history.undoMajor() == UndoResult::Done);
    EXPECT_EQ(buffer->text(), "xabc\n"); // The reload first
    EXPECT(history.undoMajor() == UndoResult::Done);
    EXPECT_EQ(buffer->text(), "abc\n");
}

TEST_CASE("a read-only buffer refuses edits, unless medit itself writes") {
    auto buffer = history_test::buffer("abc\n");
    buffer->readOnly(true);
    insert(Cursor{*buffer, 0, 0}, FString{"x"});
    erase(CursorRange{*buffer, {0, 0}, {1, 0}});
    EXPECT_EQ(buffer->text(), "abc\n");
    EXPECT(buffer->history().items().empty()); // Nothing to undo either
    {
        auto writable = Buffer::Writable{*buffer};
        insert(Cursor{*buffer, 0, 0}, FString{"x"});
    }
    EXPECT_EQ(buffer->text(), "xabc\n");
    EXPECT_TRUE(buffer->isReadOnly());
}

TEST_SUIT_END
