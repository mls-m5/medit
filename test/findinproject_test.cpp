#include "mls-unit-test/unittest.h"
#include "script/findinproject.h"
#include "script/searchresults.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace find_in_project_test {

struct Directory {
    std::filesystem::path path;

    Directory() {
        auto pattern =
            (std::filesystem::temp_directory_path() / "medit-find-XXXXXX")
                .string();
        if (!mkdtemp(pattern.data())) {
            throw std::runtime_error{"cannot create a directory"};
        }
        path = pattern;
    }
    ~Directory() {
        auto error = std::error_code{};
        std::filesystem::remove_all(path, error);
    }
    std::filesystem::path write(const std::string &name,
                                const std::string &text) {
        std::filesystem::create_directories((path / name).parent_path());
        std::ofstream{path / name, std::ios::binary} << text;
        return path / name;
    }
};

} // namespace find_in_project_test

TEST_SUIT_BEGIN(FindInProject)

TEST_CASE("globs: * stays in a directory, ** does not, ? is one character") {
    EXPECT_TRUE(globMatch("*.cpp", "a.cpp"));
    EXPECT_FALSE(globMatch("*.cpp", "src/a.cpp"));
    EXPECT_TRUE(globMatch("src/**/*.cpp", "src/a/b/c.cpp"));
    EXPECT_TRUE(globMatch("src/**/*.cpp", "src/c.cpp"));
    EXPECT_TRUE(globMatch("**", "a/b"));
    EXPECT_TRUE(globMatch("a?c", "abc"));
    EXPECT_FALSE(globMatch("a?c", "a/c"));
    EXPECT_FALSE(globMatch("a", "ab"));
}

TEST_CASE("the file filter: names anywhere, paths, and ! to leave out") {
    EXPECT_TRUE(matchesFileFilter("", "src/a.cpp"));
    EXPECT_TRUE(matchesFileFilter("*.cpp", "src/a.cpp")); // The name
    EXPECT_FALSE(matchesFileFilter("*.h", "src/a.cpp"));
    EXPECT_TRUE(matchesFileFilter("*.h, *.cpp", "src/a.cpp"));
    EXPECT_FALSE(matchesFileFilter("src/**/*.cpp, !lib/**", "lib/x/a.cpp"));
    EXPECT_FALSE(matchesFileFilter("!lib/**", "lib/a.cpp"));
    EXPECT_TRUE(matchesFileFilter("!lib/**", "src/a.cpp"));
}

TEST_CASE("files are read, open buffers' text used, binary files skipped") {
    auto dir = find_in_project_test::Directory{};
    const auto a = dir.write("a.txt", "one draw\ntwo\ndraw draw\n");
    const auto b = dir.write("b.txt", "draw on disk\n");
    const auto bin = dir.write("bin", std::string{"draw\0x", 6});
    auto files = std::vector<SearchFile>{
        {a, std::nullopt},
        {b, std::string{"draw unsaved\n"}}, // Open: its text, not the file
        {bin, std::nullopt},
        {dir.path / "missing", std::nullopt},
    };
    auto truncated = false;
    const auto results =
        searchFiles(files, Searcher{"draw", {}}, 100, truncated);
    ASSERT_EQ(results.size(), 4u);
    EXPECT_EQ(results.at(0).line, 0u);
    EXPECT_EQ(results.at(0).begin, 4u);
    EXPECT_EQ(results.at(0).text, "one draw");
    EXPECT_EQ(results.at(2).begin, 5u);
    EXPECT_EQ(results.at(3).text, "draw unsaved");
    EXPECT_FALSE(truncated);

    const auto limited = searchFiles(files, Searcher{"draw", {}}, 2, truncated);
    EXPECT_EQ(limited.size(), 2u);
    EXPECT_TRUE(truncated);
}

TEST_CASE("results are grouped by file, and each line knows its result") {
    auto results = std::vector<SearchResult>{
        {"/p/src/a.cpp", 4, 2, 6, "  draw();"},
        {"/p/src/a.cpp", 9, 0, 4, "draw"},
        {"/p/b.cpp", 0, 0, 4, "draw"},
    };
    auto lineOf = std::vector<size_t>{};
    const auto text = formatResults("header", results, "/p", lineOf);
    const auto lines = text.split('\n');
    ASSERT_EQ(lineOf.size(), 3u);
    EXPECT_EQ(static_cast<std::string>(lines.at(2)), "src/a.cpp");
    EXPECT_EQ(lineOf.at(0), 3u);
    EXPECT_EQ(lineOf.at(1), 4u);
    EXPECT_EQ(static_cast<std::string>(lines.at(6)), "b.cpp");
    EXPECT_EQ(lineOf.at(2), 7u);
    EXPECT_EQ(static_cast<std::string>(lines.at(3)), "     5:3    draw();");
    auto file = ResultsFile{"t", results, lineOf};
    EXPECT_EQ(file.resultAt(4).value(), 1u);
    EXPECT_FALSE(file.resultAt(2).has_value()); // A heading
}

TEST_SUIT_END
