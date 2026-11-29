#include "core/icommandrunner.h"
#include "files/gitstatus.h"
#include "mls-unit-test/unittest.h"
#include "script/gitblame.h"
#include "script/gitchanges.h"
#include "script/gitdiff.h"
#include "syntax/palette.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace git_diff_test {

struct Repository {
    std::filesystem::path path;
    std::unique_ptr<ICommandRunner> runner = createCommandRunner();

    Repository() {
        auto pattern =
            (std::filesystem::temp_directory_path() / "medit-diff-test-XXXXXX")
                .string();
        const auto *created = mkdtemp(pattern.data());
        if (!created) {
            throw std::runtime_error("Cannot create temporary directory");
        }
        path = std::filesystem::canonical(created);
        git({"init", "-q"});
        git({"config", "user.name", "Test"});
        git({"config", "user.email", "test@example.com"});
        git({"config", "commit.gpgsign", "false"});
    }

    ~Repository() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::string git(std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), "git");
        const auto result = runner->run({arguments, path});
        if (result.exitCode) {
            throw std::runtime_error("git failed: " + result.errors);
        }
        return result.output;
    }

    void write(const std::string &name, const std::string &content) {
        std::ofstream{path / name} << content;
    }

    GitStatusEntry status(const std::string &name) {
        for (auto &entry : parseGitStatus(git({"status",
                                               "--porcelain=v1",
                                               "-z",
                                               "--untracked-files=all"}))) {
            if (entry.path == name) {
                return entry;
            }
        }
        throw std::runtime_error("no status for " + name);
    }

    /// Runs the diff command for `name` and returns its output.
    std::string diff(const std::string &name, bool hasHead = true) {
        const auto command = gitDiffCommand(status(name), path, hasHead);
        const auto result = runner->run(command);
        if (!isGitDiffSuccess(command, result)) {
            throw std::runtime_error("diff failed: " + result.errors);
        }
        return result.output;
    }
};

CommandResult exited(int exitCode) {
    auto result = CommandResult{};
    result.exitCode = exitCode;
    return result;
}

bool contains(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
}

} // namespace git_diff_test

TEST_SUIT_BEGIN(GitDiff)

TEST_CASE("the diff command depends on the file's status") {
    const auto root = std::filesystem::path{"/repo"};
    auto modified = GitStatusEntry{};
    modified.index = 'M';
    modified.path = "a b.txt";
    ASSERT_EQ(gitDiffCommand(modified, root, true).description(),
              "git diff --no-color --no-ext-diff HEAD -- a b.txt");
    ASSERT_EQ(gitDiffCommand(modified, root, true).workingDirectory, root);

    auto renamed = modified;
    renamed.index = 'R';
    renamed.originalPath = "old.txt";
    ASSERT_EQ(gitDiffCommand(renamed, root, true).description(),
              "git diff --no-color --no-ext-diff -M HEAD -- old.txt a b.txt");

    auto untracked = modified;
    untracked.index = '?';
    untracked.worktree = '?';
    const auto untrackedCommand = gitDiffCommand(untracked, root, true);
    ASSERT_EQ(
        untrackedCommand.description(),
        "git diff --no-color --no-ext-diff --no-index -- /dev/null a b.txt");

    // --no-index reports differences with exit code 1.
    EXPECT_TRUE(isGitDiffSuccess(untrackedCommand, git_diff_test::exited(1)));
    EXPECT_FALSE(
        isGitDiffSuccess(untrackedCommand, git_diff_test::exited(128)));
    EXPECT_FALSE(isGitDiffSuccess(gitDiffCommand(modified, root, true),
                                  git_diff_test::exited(1)));
}

TEST_CASE("diffs of modified, staged, untracked, renamed and deleted files") {
    git_diff_test::Repository repo;
    const auto odd = std::string{"say \"hi\" $HOME `x`.txt"};
    repo.write(odd, "one\ntwo\n");
    repo.write("old name.txt", "keep\nthis\n");
    repo.write("gone.txt", "bye\n");
    repo.git({"add", "--all"});
    repo.git({"commit", "-q", "-m", "base"});

    repo.write(odd, "one\nTWO\n"); // Unstaged change.
    repo.git({"mv", "old name.txt", "new name.txt"});
    repo.write("staged.txt", "first\n");
    repo.git({"add", "staged.txt"});
    repo.write("staged.txt", "first\nsecond\n"); // Staged and unstaged.
    repo.write("untracked.txt", "fresh\n");
    std::filesystem::remove(repo.path / "gone.txt");

    const auto modified = repo.diff(odd);
    EXPECT_TRUE(git_diff_test::contains(modified, "-two\n+TWO\n"));

    const auto staged = repo.diff("staged.txt");
    EXPECT_TRUE(git_diff_test::contains(staged, "+first\n+second\n"));

    const auto untracked = repo.diff("untracked.txt");
    EXPECT_TRUE(git_diff_test::contains(untracked, "+fresh\n"));

    const auto renamed = repo.diff("new name.txt");
    EXPECT_TRUE(git_diff_test::contains(renamed, "rename from old name.txt"));
    EXPECT_TRUE(git_diff_test::contains(renamed, "rename to new name.txt"));

    const auto deleted = repo.diff("gone.txt");
    EXPECT_TRUE(git_diff_test::contains(deleted, "-bye\n"));
}

TEST_CASE("a repository without commits shows whole files") {
    git_diff_test::Repository repo;
    repo.write("a.txt", "new\n");
    repo.git({"add", "a.txt"});
    EXPECT_TRUE(git_diff_test::contains(repo.diff("a.txt", false), "+new\n"));
}

TEST_CASE("diff lines get colors by kind") {
    const auto text = formatGitDiff("diff --git a/x b/x\n"
                                    "--- a/x\n"
                                    "+++ b/x\n"
                                    "@@ -1 +1 @@\n"
                                    "-old\n"
                                    "+new\n"
                                    " same");
    const auto lines = text.split('\n');
    ASSERT_EQ(lines.size(), 7u);
    ASSERT_EQ(lines.at(0).front().f, Palette::comment);
    ASSERT_EQ(lines.at(1).front().f, Palette::comment);
    ASSERT_EQ(lines.at(2).front().f, Palette::comment);
    ASSERT_EQ(lines.at(3).front().f, Palette::statement);
    ASSERT_EQ(lines.at(4).front().f, Palette::error);
    ASSERT_EQ(lines.at(5).front().f, Palette::string);
    ASSERT_EQ(lines.at(6).front().f, Palette::standard);
}

TEST_CASE("a line of a diff is found in the file") {
    const auto diff = std::string{"diff --git a/x b/x\n" // 0
                                  "--- a/x\n"
                                  "+++ b/x\n"
                                  "@@ -1,3 +1,3 @@\n"   // 3
                                  " one\n"              // 4: line 0
                                  "-two\n"              // 5: where line 1 is
                                  "+TWO\n"              // 6: line 1
                                  " three\n"            // 7: line 2
                                  "@@ -10,2 +10,3 @@\n" // 8: line 9
                                  " ten\n"              // 9: line 9
                                  "+new\n"              // 10: line 10
                                  "\\ No newline at end of file\n"
                                  " eleven"}; // 12: line 11
    EXPECT_EQ(gitDiffFileLine(diff, 0), 0u);
    EXPECT_EQ(gitDiffFileLine(diff, 3), 0u);
    EXPECT_EQ(gitDiffFileLine(diff, 4), 0u);
    EXPECT_EQ(gitDiffFileLine(diff, 5), 1u);
    EXPECT_EQ(gitDiffFileLine(diff, 6), 1u);
    EXPECT_EQ(gitDiffFileLine(diff, 7), 2u);
    EXPECT_EQ(gitDiffFileLine(diff, 8), 9u);
    EXPECT_EQ(gitDiffFileLine(diff, 9), 9u);
    EXPECT_EQ(gitDiffFileLine(diff, 10), 10u);
    EXPECT_EQ(gitDiffFileLine(diff, 12), 11u);
    EXPECT_EQ(gitDiffFileLine(diff, 100), 12u); // Past the end: after it
}

TEST_CASE("paths of files that are gone are made canonical without throwing") {
    git_diff_test::Repository repo;
    // .git/index.lock exists only while git writes the index.
    const auto lock = repo.path / ".git" / "index.lock";
    EXPECT_EQ(canonicalPath(lock), lock);
    EXPECT_EQ(canonicalPath(repo.path / "gone" / "x"), repo.path / "gone/x");
}

TEST_CASE("git diff -U0 gives the added, changed and removed lines") {
    const auto changes = parseLineChanges("diff --git a/x b/x\n"
                                          "--- a/x\n"
                                          "+++ b/x\n"
                                          "@@ -2 +2 @@\n" // Changed
                                          "-b\n"
                                          "+B\n"
                                          "@@ -4,0 +5,2 @@\n" // Added
                                          "+new\n"
                                          "+new\n"
                                          "@@ -8,2 +9,0 @@\n" // Removed
                                          "-gone\n"
                                          "-gone\n");
    ASSERT_EQ(changes.size(), 4u);
    EXPECT_TRUE((changes.at(0) == LineChange{LineChange::Modified, 1}));
    EXPECT_TRUE((changes.at(1) == LineChange{LineChange::Added, 4}));
    EXPECT_TRUE((changes.at(2) == LineChange{LineChange::Added, 5}));
    EXPECT_TRUE((changes.at(3) == LineChange{LineChange::Removed, 9}));
}

TEST_CASE("the changed lines of a file in a repository") {
    git_diff_test::Repository repo;
    repo.write("a.txt", "1\n2\n3\n4\n");
    repo.git({"add", "a.txt"});
    repo.git({"commit", "-q", "-m", "base"});
    repo.write("a.txt", "1\nTWO\n3\n4\nfive\n");
    auto runner = createCommandRunner();
    const auto changes = gitLineChanges(*runner, repo.path / "a.txt");
    ASSERT_EQ(changes.size(), 2u);
    EXPECT_TRUE((changes.at(0) == LineChange{LineChange::Modified, 1}));
    EXPECT_TRUE((changes.at(1) == LineChange{LineChange::Added, 4}));
    // Not in a repository: nothing.
    EXPECT_EQ(gitLineChanges(*runner, "/").size(), 0u);
}

TEST_SUIT_END

TEST_SUIT_BEGIN(GitBlame)

TEST_CASE("git blame --porcelain gives who changed each line") {
    const auto hash = std::string(40, 'a');
    const auto zero = std::string(40, '0');
    const auto lines = parseBlame(hash +
                                  " 1 1 2\n"
                                  "author Ann\n"
                                  "author-time 1764000000\n"
                                  "author-tz +0100\n"
                                  "summary First\n"
                                  "filename a.txt\n"
                                  "\tone\n" +
                                  hash + " 2 2\n" + "\ttwo\n" + zero +
                                  " 3 3 1\n"
                                  "author Not Committed Yet\n"
                                  "summary Version of a.txt\n"
                                  "\tthree\n");
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines.at(0).author, "Ann");
    EXPECT_EQ(lines.at(0).timeZone, 60);
    EXPECT_TRUE(lines.at(1) == lines.at(0)); // Said once for its commit
    EXPECT_FALSE(lines.at(2).isCommitted());
    // 2025-11-24 16:00 UTC, 17:00 in +0100.
    EXPECT_EQ(formatBlame(lines.at(0)), "Ann, 2025-11-24: First");
    EXPECT_EQ(formatBlame(lines.at(2)), "not committed yet");
}

TEST_CASE("the date of a blame is the author's own") {
    auto line = BlameLine{};
    line.hash = std::string(40, 'b');
    line.author = "Bo";
    line.summary = "Late";
    line.time = 1764028800; // 2025-11-25 00:00 UTC
    line.timeZone = -60;
    EXPECT_EQ(formatBlame(line), "Bo, 2025-11-24: Late");
}

TEST_CASE("the blame of a file in a repository") {
    git_diff_test::Repository repo;
    repo.write("a.txt", "1\n2\n");
    repo.git({"add", "a.txt"});
    repo.git({"commit", "-q", "-m", "base"});
    repo.write("a.txt", "1\nTWO\n3\n");
    auto runner = createCommandRunner();
    const auto lines = gitBlame(*runner, repo.path / "a.txt");
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines.at(0).author, "Test");
    EXPECT_EQ(lines.at(0).summary, "base");
    EXPECT_FALSE(lines.at(1).isCommitted());
    EXPECT_FALSE(lines.at(2).isCommitted());
    // Not in a repository: nothing.
    EXPECT_EQ(gitBlame(*runner, "/").size(), 0u);
}

TEST_CASE("status text is cut by characters to the room there is") {
    EXPECT_EQ(fitStatusText("short", 30).value(), "short");
    EXPECT_EQ(fitStatusText("abcdefghijklmnopqrstuvwxyz", 20).value(),
              "abcdefghijklmnopqrs…");
    EXPECT_EQ(fitStatusText("åäöåäöåäöåäöåäöåäöåäöåäö", 20).value(),
              "åäöåäöåäöåäöåäöåäöå…");
    EXPECT_FALSE(fitStatusText("anything", 19).has_value());
}

TEST_SUIT_END
