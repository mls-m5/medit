#include "mls-unit-test/unittest.h"
#include "mock/screen/mockscreen.h"
#include "text/buffer.h"
#include "text/displaycolumns.h"
#include "views/quicklist.h"
#include <string>
#include <vector>

namespace quick_list_test {

using Values = std::vector<std::string>;

QuickList::PopulateRetT items(const Values &values) {
    auto ret = QuickList::PopulateRetT{};
    for (auto &value : values) {
        ret.push_back({FString{value}, value, 0, {}});
    }
    return ret;
}

Values search(QuickList &list, const std::string &text) {
    list.buffer().text(text);
    list.filter();
    return list.shownValues();
}

} // namespace quick_list_test

TEST_SUIT_BEGIN(QuickList)

TEST_CASE("typed text filters and ranks, empty text keeps the given order") {
    using quick_list_test::Values;
    auto list = QuickList{
        nullptr, [] {
            return quick_list_test::items(
                {"debug_run", "git_commit_amend", "git_commit", "run"});
        }};
    list.visible(true);
    EXPECT_TRUE(list.shownValues() ==
                (Values{"debug_run", "git_commit_amend", "git_commit", "run"}));
    EXPECT_TRUE(quick_list_test::search(list, "git commit") ==
                (Values{"git_commit", "git_commit_amend"}));
    EXPECT_TRUE(quick_list_test::search(list, "run").front() == "run");
    EXPECT_TRUE(quick_list_test::search(list, "gca") ==
                (Values{"git_commit_amend"}));
    EXPECT_TRUE(quick_list_test::search(list, "xyz").empty());
    EXPECT_TRUE(quick_list_test::search(list, "  ").size() == 4u);
}

TEST_CASE("the list is read when shown, not on every key") {
    auto reads = 0;
    auto list = QuickList{nullptr, [&reads] {
                              ++reads;
                              return quick_list_test::items({"a", "b"});
                          }};
    list.visible(true);
    quick_list_test::search(list, "a");
    quick_list_test::search(list, "b");
    ASSERT_EQ(reads, 1);
    list.visible(true);
    ASSERT_EQ(reads, 2);
}

TEST_CASE("at most maxShown rows are shown") {
    auto values = quick_list_test::Values{};
    for (size_t i = 0; i < QuickList::maxShown + 50; ++i) {
        values.push_back("item" + std::to_string(i));
    }
    auto list = QuickList{nullptr,
                          [&values] { return quick_list_test::items(values); }};
    list.visible(true);
    ASSERT_EQ(list.shownValues().size(), QuickList::maxShown);
    ASSERT_EQ(quick_list_test::search(list, "item").size(),
              QuickList::maxShown);
}

TEST_CASE("rows fit the largest width, keeping the end of long texts") {
    auto list = QuickList{nullptr, [] {
                              return quick_list_test::items(
                                  {"src/views/settingswindow.cpp", "a.cpp"});
                          }};
    list.maxRowWidth(20);
    list.visible(true);
    quick_list_test::search(list, "");
    auto screen = MockScreen{};
    screen.mock_draw_3.nice();
    auto rows = std::vector<std::string>{};
    screen.mock_draw_3.onCall([&](size_t, size_t, FStringView text) {
        rows.push_back(static_cast<std::string>(FString{text}));
    });
    list.list().height(5);
    list.list().draw(screen);
    for (auto &row : rows) {
        EXPECT_TRUE(textColumns(FString{row}) <= 20);
    }
    auto joined = std::string{};
    for (auto &row : rows) {
        joined += row + "\n";
    }
    // 18 columns for the text: the last 17 characters after "…".
    EXPECT_NE(joined.find("…ettingswindow.cpp"), std::string::npos);
}

TEST_CASE("a line and a column after a colon, as in other editors") {
    auto where = splitLineSuffix("main.cpp:120");
    EXPECT_EQ(where.text, "main.cpp");
    EXPECT_EQ(where.line.value_or(0), 120u);
    EXPECT_FALSE(where.column.has_value());

    where = splitLineSuffix("src/main.cpp:120:5\n");
    EXPECT_EQ(where.text, "src/main.cpp");
    EXPECT_EQ(where.line.value_or(0), 120u);
    EXPECT_EQ(where.column.value_or(0), 5u);

    where = splitLineSuffix("main.cpp");
    EXPECT_EQ(where.text, "main.cpp");
    EXPECT_FALSE(where.line.has_value());
    where = splitLineSuffix("main.cpp:"); // Nothing after the colon yet
    EXPECT_EQ(where.text, "main.cpp:");
    EXPECT_FALSE(where.line.has_value());
    where = splitLineSuffix("12"); // A name made of digits
    EXPECT_EQ(where.text, "12");
    EXPECT_FALSE(where.line.has_value());
}

TEST_CASE("a file location under a column in a compiler's message") {
    const auto line =
        std::string{"src/main.cpp:120:5: error: expected ';' (in x.h:3)"};
    auto where = fileLocationAt(line, 4); // In "main"
    ASSERT_EQ(where.has_value(), true);
    EXPECT_EQ(where->text, "src/main.cpp");
    EXPECT_EQ(where->line.value_or(0), 120u);
    EXPECT_EQ(where->column.value_or(0), 5u);

    where = fileLocationAt(line, line.find("x.h")); // Without the brackets
    ASSERT_EQ(where.has_value(), true);
    EXPECT_EQ(where->text, "x.h");
    EXPECT_EQ(where->line.value_or(0), 3u);

    EXPECT_FALSE(fileLocationAt(line, line.find("error")).has_value());
    EXPECT_FALSE(fileLocationAt(line, line.find(' ')).has_value());
    EXPECT_FALSE(fileLocationAt(line, 1000).has_value());
}

TEST_SUIT_END
