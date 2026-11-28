#include "mls-unit-test/unittest.h"
#include "script/gitlog.h"
#include "syntax/palette.h"
#include "text/fstring.h"
#include <string>

TEST_SUIT_BEGIN(GitLog)

TEST_CASE("log lines are aligned and colored, graph-only lines kept") {
    const auto output = std::string{"*   \x1f"
                                    "a1b2c3d\x1f"
                                    "2026-11-28\x1f"
                                    "Ann\x1f"
                                    "HEAD -> main, tag: v1\x1f"
                                    "Merge x\n"
                                    "|\\  \n"
                                    "| * \x1f"
                                    "0f0f0f0\x1f"
                                    "2026-11-27\x1f"
                                    "Bo\x1f\x1f"
                                    "A \x1f subject\n"};
    const auto text = formatGitLog(output);
    ASSERT_EQ(static_cast<std::string>(text),
              "*   a1b2c3d 2026-11-28 Ann (HEAD -> main, tag: v1) Merge x\n"
              "|\\  \n"
              "| * 0f0f0f0 2026-11-27 Bo A \x1f subject");
    auto lines = text.split('\n');
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_TRUE(lines.at(0).at(0).f == Palette::comment);     // The graph.
    EXPECT_TRUE(lines.at(0).at(4).f == Palette::statement);   // The hash.
    EXPECT_TRUE(lines.at(0).at(12).f == Palette::comment);    // The date.
    EXPECT_TRUE(lines.at(0).at(23).f == Palette::identifier); // The author.
    EXPECT_TRUE(lines.at(0).at(27).f == Palette::string);     // The refs.
}

TEST_CASE("the commit is found after the graph") {
    EXPECT_TRUE(gitLogCommit(FString{"*   a1b2c3d 2026-11-28 Ann x"}) ==
                std::optional<std::string>{"a1b2c3d"});
    EXPECT_TRUE(gitLogCommit(FString{"| | * 0f0f0f0 date"}) ==
                std::optional<std::string>{"0f0f0f0"});
    EXPECT_TRUE(gitLogCommit(FString{"a1b2c3d"}) ==
                std::optional<std::string>{"a1b2c3d"});
    EXPECT_FALSE(gitLogCommit(FString{"|\\  "}));
    EXPECT_FALSE(gitLogCommit(FString{""}));
    // Not a hash: a word that starts with hex letters.
    EXPECT_FALSE(gitLogCommit(FString{"* beefy subject"}));
    EXPECT_FALSE(gitLogCommit(FString{"* abc subject"})); // Too short.
}

TEST_CASE("the log of one file follows renames without the graph") {
    const auto all = gitLogCommand("/repo");
    EXPECT_TRUE(all.arguments.at(2) == "--graph");
    EXPECT_TRUE(all.workingDirectory == "/repo");
    const auto one = gitLogCommand("/repo", "src/a.cpp");
    EXPECT_TRUE(std::find(one.arguments.begin(),
                          one.arguments.end(),
                          "--graph") == one.arguments.end());
    EXPECT_TRUE(one.arguments.back() == "src/a.cpp");
    EXPECT_TRUE(*(one.arguments.end() - 3) == "--follow");
}

TEST_SUIT_END
