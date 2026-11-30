#include "files/ifilesystem.h"
#include "files/restrictedfilesystem.h"
#include "mls-unit-test/unittest.h"
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace restricted_test {

/// project/ (allowed) and outside/, in a directory of their own
struct Directories {
    std::filesystem::path base =
        std::filesystem::temp_directory_path() /
        ("medit-restricted-test-" + std::to_string(::getpid()));
    std::filesystem::path project = base / "project";
    std::filesystem::path outside = base / "outside";

    Directories() {
        std::filesystem::remove_all(base);
        std::filesystem::create_directories(project / "src");
        std::filesystem::create_directories(outside);
        std::ofstream{project / "src" / "main.cpp"} << "inside";
        std::ofstream{outside / "secret.txt"} << "secret";
    }
    ~Directories() {
        auto ec = std::error_code{};
        std::filesystem::remove_all(base, ec);
    }
};

} // namespace restricted_test

TEST_SUIT_BEGIN(RestrictedFileSystem)

TEST_CASE("inside the roots everything works; outside nothing exists") {
    auto d = restricted_test::Directories{};
    auto fs = RestrictedFileSystem{localFileSystem(), {d.project}};

    EXPECT_EQ(fs.read(d.project / "src" / "main.cpp").value_or(""), "inside");
    EXPECT_TRUE(fs.stat(d.project / "src").isDirectory);
    EXPECT_TRUE(fs.write(d.project / "new.txt", "written"));

    EXPECT_FALSE(fs.read(d.outside / "secret.txt").has_value());
    EXPECT_FALSE(fs.stat(d.outside / "secret.txt").exists);
    EXPECT_FALSE(fs.read(d.project / ".." / "outside" / "secret.txt"));
    EXPECT_FALSE(fs.write(d.outside / "planted.txt", "x"));
    EXPECT_FALSE(std::filesystem::exists(d.outside / "planted.txt"));
    EXPECT_FALSE(fs.rename(d.project / "new.txt", d.outside / "moved.txt"));
    EXPECT_FALSE(fs.removeFile(d.outside / "secret.txt"));
    EXPECT_TRUE(std::filesystem::exists(d.outside / "secret.txt"));
    EXPECT_TRUE(fs.list(d.outside, {}).empty());
}

TEST_CASE("a link inside that leads outside is outside") {
    auto d = restricted_test::Directories{};
    std::filesystem::create_symlink(d.outside / "secret.txt",
                                    d.project / "link.txt");
    std::filesystem::create_directory_symlink(d.outside, d.project / "dir");
    auto fs = RestrictedFileSystem{localFileSystem(), {d.project}};

    EXPECT_FALSE(fs.read(d.project / "link.txt").has_value());
    EXPECT_FALSE(fs.read(d.project / "dir" / "secret.txt").has_value());
    for (auto &file : fs.list(d.project, {})) {
        EXPECT_NE(file.filename(), "link.txt");
    }
}

TEST_CASE("more roots than one") {
    auto d = restricted_test::Directories{};
    auto fs = RestrictedFileSystem{localFileSystem(), {d.project, d.outside}};
    EXPECT_EQ(fs.read(d.outside / "secret.txt").value_or(""), "secret");
}

TEST_CASE("a denied folder stays closed inside a root") {
    auto d = restricted_test::Directories{};
    std::filesystem::create_directories(d.project / ".config" / "medit");
    std::ofstream{d.project / ".config" / "medit" / "settings.json"} << "{}";
    auto fs = RestrictedFileSystem{
        localFileSystem(), {d.project}, {d.project / ".config" / "medit"}};
    EXPECT_FALSE(
        fs.read(d.project / ".config" / "medit" / "settings.json").has_value());
    EXPECT_FALSE(fs.write(d.project / ".config" / "medit" / "settings.json",
                          R"({"share_outside_project": "on"})"));
    EXPECT_TRUE(fs.read(d.project / "src" / "main.cpp").has_value());
}

TEST_SUIT_END
