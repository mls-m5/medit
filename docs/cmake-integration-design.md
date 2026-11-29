# CMake integration: configurations, targets and tests

Status: proposal, not implemented. Builds on the variables and configuration
layers in `docs/build-configurations-design.md` and needs those first.

## Goals

1. medit reads a CMake project's **configurations** from `CMakePresets.json`
   and from existing build directories.
2. It reads the **targets** (the executables) and the **tests** of the
   current configuration's build directory.
3. A list popup shows the tests and executables. The selected entry is the
   **current run target**. F5 debugs it and the `run` command runs it.
4. A test executable that holds many suites, such as `medit_tests`, can be
   run per suite or per test case, not only as a whole.

## What CMake offers

| Source | Gives | Notes |
|---|---|---|
| `CMakePresets.json`, `CMakeUserPresets.json` | configure presets: name, `binaryDir`, `cacheVariables` (`CMAKE_BUILD_TYPE`), `generator`; build and test presets | JSON, needs no build. `inherits` and macros such as `${sourceDir}` must be resolved |
| `CMakeCache.txt` in `build/*/` | which build directories exist, and their `CMAKE_BUILD_TYPE` | Fallback when there are no presets; finds today's `build/default` |
| CMake File API, `codemodel-v2` | every target with type (`EXECUTABLE`, libraries, ...), artifact path and source files | A query file must exist in `${BUILD_DIR}/.cmake/api/v1/query/` **before** CMake configures; the reply is written to `.../reply/` |
| `ctest --show-only=json-v1` | every test: name, command line, `WORKING_DIRECTORY`, `LABELS` | Exists since CMake 3.14. In this repository it lists only `json_test` and `medit_tests` |
| The test program itself | test suites and test cases | For mls-unit-test, `medit_tests -l` lists suites and cases; `medit_tests <suite> --test <case>` runs one |

The File API is the supported way to get targets; parsing the generated
Makefiles or `build.ninja` is not. Its source lists also let medit map the
current file to a target, so that F5 in `test/gitdiff_test.cpp` can suggest
the right test.

## Structure

```text
 CMakePresets.json ─┐
 build/*/CMakeCache ┼─► CMakeLoader (job thread) ──► BuildModel snapshot ──► Project
 File API reply   ──┤        │ uses ICommandRunner                (GUI thread)  │
 ctest json       ──┘        ▼                                                  ▼
                       test listers (mls-unit-test, later gtest)     targets popup, F5, ${TARGET_PATH}
```

```cpp
struct BuildConfiguration {
    std::string name;                  // "default", or the preset's name
    std::filesystem::path buildDir;    // The default for ${BUILD_DIR}
    std::string buildType;             // The default for ${BUILD_TYPE}
    bool fromPresets = false;          // Read-only in the settings window
};

struct RunTarget {
    enum Kind { Executable, Test, TestSuite, TestCase } kind;
    std::string name;                     // "medit", "medit_tests", "gitdiff_test"
    std::string parent;                   // The test for a suite, the suite for a case
    std::vector<std::string> command;     // Program and arguments
    std::filesystem::path workingDirectory;
    std::vector<std::filesystem::path> sources; // From the File API, if any
};

/// Immutable: replaced as a whole when anything is reloaded.
struct BuildModel {
    std::vector<BuildConfiguration> configurations;
    std::vector<RunTarget> targets;   // For the current configuration
    std::string error;                // Why something is missing, for the status line
};
```

- `CMakeLoader` is one implementation of a small `IBuildSystemLoader`
  interface. Meson or Cargo can be added later without touching the views.
- All loading happens on the job thread, through `IFileSystem` and
  `ICommandRunner`, so tests use the in-memory file system and a fake runner.
  The result is posted to the GUI thread and stored in `Project` like the
  file snapshot (`docs/project-design.md`). Subscribers are told when it
  changes.
- The configurations become the configuration layer: a preset's `binaryDir`
  and `CMAKE_BUILD_TYPE` give `${BUILD_DIR}` and `${BUILD_TYPE}`, and the
  `configurations` object in `.medit.json` may override them by name.

## Loading

1. **Configurations**: read the presets files when they exist. Otherwise
   list `build/*/CMakeCache.txt`. Always add `default` when neither gives
   any.
2. **Query**: before configure runs, medit writes
   `${BUILD_DIR}/.cmake/api/v1/query/client-medit/query.json` asking for
   `codemodel` v2. The `configure` command from the configurations design
   does this. For a build directory that was configured without the query,
   the loader writes the query and shows "configure again to list the
   targets". It does not run CMake by itself.
3. **Targets**: read `reply/index-*.json` (the newest), then the codemodel
   and the target files. Keep `EXECUTABLE` targets, with their artifact
   path, made absolute from `${BUILD_DIR}`. A multi-config generator gives
   one codemodel configuration per build type; take the one matching
   `${BUILD_TYPE}`.
4. **Tests**: run `ctest --test-dir "${BUILD_DIR}" --show-only=json-v1` and
   take name, command and `WORKING_DIRECTORY`.
5. **Suites and cases**: for each test whose program is a known kind, run
   its list command on demand: the first time the popup expands that test,
   not at every load. This runs a test binary, and starting a large one can
   take a while.
   - mls-unit-test is recognized by `-l` printing "available tests:". Then
     `Test Suit: NAME` lines are suites, and indented lines are cases. A
     suite runs as `<command> NAME`, a case as `<command> NAME --test CASE`.
   - GoogleTest (`--gtest_list_tests`, `--gtest_filter=`) is a later step.
   - A project can set `test.list_command` to override the detection.
6. **Reload**: watch the presets files, `${BUILD_DIR}/.cmake/api/v1/reply/`
   and `${BUILD_DIR}/CTestTestfile.cmake` through the project's
   `FileWatcher`, debounced as for the file list. A finished build or
   configure also reloads, because a new test may have been added.

## The targets popup

- The palette command `select_target` opens a `QuickListControl` popup, like
  the locator. Its sections:
  - **Tests**, with suites and cases indented below each test. Enter or
    Right on a test lists its suites the first time.
  - **Executables**, with targets that are also tests shown only once.
- Typing filters, as in the locator. The current entry is marked, and
  targets whose sources contain the current file come first.
- Choosing an entry makes it the current run target. It is stored with the
  current configuration in the per-user state file, so it survives a
  restart.
- The current target sets `${TARGET}`, `${TARGET_PATH}` and `${TEST}`. It is
  shown in the status line next to the configuration, for example
  `default · gitdiff_test`.

## Keys and commands

| Key | Command | What it does |
|---|---|---|
| F5 | `debug_run` (today) | Debugs the current target: its command and working directory go to gdb. With no target selected, it opens the popup |
| Ctrl+F5 | `run` | Runs the current target in the console, without the debugger |
| — | `test` | Runs the whole `test` command (all of ctest) |
| — | `test_current` | Runs the current test, suite or case in the console |
| — | `select_target`, `select_configuration` | The popups |

- An explicit `run`, `debug.command` or `debug.working_dir` in the settings
  still wins over the current target. The target's command is the default
  behind them, through `${TARGET_PATH}` and its working directory.
- For a ctest test, `test_current` runs `ctest --test-dir "${BUILD_DIR}" -R
  "^name$"`, so the properties set in CMake apply. For a suite or a case it
  runs the program directly, with the arguments above, in the test's
  `WORKING_DIRECTORY`.
- Build first: F5 and Ctrl+F5 save and build first, like Ctrl+B. They start
  the program only if the build succeeds (`build(env, then)` already has the
  callback).
- Ctrl+R stays `rename_symbol`. Qt Creator uses Ctrl+R for run, but that
  binding is taken.

## Later

- Showing test results per case (pass/fail marks in the popup, a jump to the
  failing `EXPECT` from the console output).
- Running the tests of the current file directly, from the source mapping.
- Build presets and test presets, beyond the configure presets.
- Other build systems through `IBuildSystemLoader`.

## Plan

Each step is a separate commit with tests:

1. `BuildModel`, `RunTarget` and the presets/`CMakeCache.txt` reader, with
   in-memory file system tests (`inherits`, macros, missing files).
2. The File API query and reply reader. The tests use a reply captured from
   this repository's build, stored under `test/res/`.
3. The ctest JSON reader, and the mls-unit-test `-l` parser with a fake
   `ICommandRunner`.
4. The loader on the job thread, the snapshot in `Project`, and reloading on
   watched files.
5. The `select_target` popup, the per-user state, and `${TARGET}`,
   `${TARGET_PATH}` and `${TEST}`.
6. F5, Ctrl+F5 and `test_current` using the current target; build first.

## Questions for the operator

1. F5 debugs and Ctrl+F5 runs without the debugger (the proposal), or the
   other way around?
2. Should F5 build first? The proposal says yes, like Ctrl+B saves first.
3. Is running test binaries with `-l` to list suites acceptable? It runs
   project code when the popup expands a test.
4. Is a CMake older than 3.20 a concern? It changes the default `test`
   command and whether `--test-dir` can be used.
