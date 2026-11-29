# Variables, settings layers and build configurations

Status: proposal, not implemented. Needs the operator's decisions on the
questions at the end before step 1. The CMake loader that fills
configurations, targets and tests from a build directory is designed in
`docs/cmake-integration-design.md`.

## Goals

1. Commands (build, run, test, debug) can use variables that medit sets,
   such as `${BUILD_DIR}` and `${WORKING_DIR}`, instead of repeating paths.
2. A CMake project works without any `.medit.json`: the default commands
   configure, build and test in `build/default` through those variables.
3. Settings come in three layers that a user edits: **global**, **project**
   and **configuration** (for example "debug" and "release" of one project),
   above medit's defaults.
4. Build, run and test get a working directory of their own. This replaces
   the `cd build/default ; ...` prefixes and the open todo item "a working dir
   for build/run".

## Current state

| Area | Today |
|---|---|
| `build`, `run` | Shell strings run with `Command::shell(command, root)`, always in the project root |
| `debug.command`, `debug.working_dir` | The program for gdb and its directory, relative to the root, created if missing (`e22fd6a`) |
| Default build | `Project::guessBuildCommand()`: `cd root ; mkdir -p build/default ; cd build/default ; cmake ../.. ... ; cmake --build .` when there is a `CMakeLists.txt` |
| Layers | `settingsSchema()` with project → global (`~/.config/medit/settings.json`) → default; `global` marks the settings that may be global |
| Tests | Only through the build command (`... ; ctest .`) |
| clangd | `locateClangCompileCommands()` searches the whole current directory recursively for `compile_commands.json` |

medit's own `.medit.json` shows the problems. `build/default` is written three
times (the build, the run and the debug settings). The `debug2` entry is an
unofficial second configuration that nothing reads.

## Variables

### Syntax

- `${NAME}` is a medit variable. Only the braced form is expanded, so `$HOME`
  and `$1` stay the shell's.
- `${NAME}` with a name medit does not know is left as it is, for the shell
  (`${HOME}` keeps working). The settings window marks unknown names, so a
  typo such as `${BUIDL_DIR}` is visible before it runs.
- `$${` gives a literal `${`.
- Values are substituted as they are, without quoting, like Qt Creator and VS
  Code do. A command that may meet spaces quotes the variable:
  `"${BUILD_DIR}"`. The default commands do. Rejected alternatives:
  - Substituting shell-quoted values breaks `"${BUILD_DIR}/x"`.
  - Exporting the variables to the environment under the same names changes
    the build itself: for example `make` reads `BUILD_DIR` from the
    environment.
- Variables may refer to each other. Expansion is repeated until nothing
  changes, at most 8 rounds; a cycle is reported as an error and the command
  is not run.
- Expansion applies to every command and path setting: `build`, `configure`,
  `run`, `test`, `debug.command`, `working_dir` and `debug.working_dir`. It
  does not apply to editor settings.
- A relative path, after expansion, is relative to `${PROJECT_DIR}`.

### Built-in variables

| Name | Default | Settable | Meaning |
|---|---|---|---|
| `PROJECT_DIR` | the project root | no | where `.medit.json` is, or the found root |
| `SOURCE_DIR` | `${PROJECT_DIR}` | yes | the top `CMakeLists.txt` |
| `CONFIGURATION` | `default` | no (select it) | the name of the current configuration |
| `BUILD_DIR` | `${PROJECT_DIR}/build/${CONFIGURATION}` | yes | the build tree |
| `BUILD_TYPE` | `Debug` | yes | `CMAKE_BUILD_TYPE` |
| `WORKING_DIR` | `${BUILD_DIR}` | yes | where run, test and debug start |
| `FILE` | the current editor's file | no | for commands such as formatting one file |
| `TARGET`, `TARGET_PATH` | the current run target (see the CMake design) | no | the name and the absolute path of the executable |
| `TEST` | the current test, if it is one | no | the ctest name of the test |

I read your example ("make `$WORKING_DIR` be `$BUILD_DIR/build/default`") to
mean that `BUILD_DIR` is `build/default` under the project, and `WORKING_DIR`
is `BUILD_DIR`. That is what the table says.

The settable variables are ordinary settings in the schema, in a new
"Paths" section: `source_dir`, `build_dir`, `build_type` and `working_dir`.
User-defined variables go in a `variables` object. They use the same syntax,
and the names of built-in variables may not be used for them:

```json
{
    "variables": { "TEST_DATA": "${SOURCE_DIR}/test/data" }
}
```

### Implementation sketch

```cpp
/// The variables of the current configuration, ready to expand.
class Variables {
public:
    /// `text` with every known ${NAME} replaced. On a cycle or too deep
    /// nesting, `error` says which name and the result is empty.
    std::string expand(std::string_view text, std::string &error) const;
    std::filesystem::path expandPath(std::string_view text,
                                     std::string &error) const;
    std::vector<std::string> unknownNames(std::string_view text) const;
};
```

`Project` builds a `Variables` snapshot on the GUI thread whenever the
settings, the current configuration, the current file or the current target
change. `build()`, `run()`, `debug()` and the new `test()` expand their
commands just before running them. The snapshot is a small map, rebuilt
rarely, so it is not performance-sensitive.

## Default commands

These replace `guessBuildCommand()`, and apply when the project has a
`CMakeLists.txt` and sets no command of its own:

| Setting | Default | Runs in |
|---|---|---|
| `configure` (new) | `cmake -S "${SOURCE_DIR}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=${BUILD_TYPE} -DCMAKE_EXPORT_COMPILE_COMMANDS=ON` | `${PROJECT_DIR}` |
| `build` | `cmake --build "${BUILD_DIR}" -j` | `${PROJECT_DIR}` |
| `test` (new) | `ctest --test-dir "${BUILD_DIR}" --output-on-failure` | `${PROJECT_DIR}` |
| `run` | `"${TARGET_PATH}"` | `${WORKING_DIR}` |
| `debug.command` | `${TARGET_PATH}` | `debug.working_dir`, default `${WORKING_DIR}` |

- Build (Ctrl+B) runs `configure` first when `${BUILD_DIR}/CMakeCache.txt`
  is missing. Otherwise CMake reconfigures by itself when a `CMakeLists.txt`
  changes. A `configure` command in the palette forces it, for example after
  changing `build_type`.
- `cmake -B` creates the build directory. That covers the `mkdir -p` you
  added by hand. Any `working_dir` that does not exist is created before the
  command runs, as `debug.working_dir` already is.
- `ctest --test-dir` needs CMake 3.20; the local CMake is 3.25. With an older
  CMake the default falls back to `cd "${BUILD_DIR}" && ctest`.
- Without a CMake project the defaults are empty, as today.

With these defaults, the medit repository needs no build, run or debug
lines at all, once a run target is selected. Its `.medit.json` could shrink
to the editor settings.

## Settings layers

From strongest to weakest:

1. **Configuration**: the current configuration's object in the project's
   `configurations` (or one loaded from CMake presets, see the CMake design).
2. **Project**: the top level of `.medit.json`.
3. **Global**: `~/.config/medit/settings.json`, for settings marked `global`.
4. **Default**: the schema.

```json
{
    "tab_width": 4,
    "build_type": "Debug",
    "configurations": {
        "default": {},
        "release": { "build_type": "Release" },
        "asan": {
            "build_dir": "${PROJECT_DIR}/build/asan",
            "configure": "cmake -S . -B \"${BUILD_DIR}\" -DCMAKE_CXX_FLAGS=-fsanitize=address"
        }
    }
}
```

- A setting gets a new flag, `perConfiguration`, next to `global`. It holds
  for the "Paths" settings, `configure`, `build`, `run`, `test`, `debug.*` and
  `variables`. Editor settings such as `tab_width` stay per project.
- `variables` objects are merged by name across the layers, not replaced.
- Without `configurations` there is one implicit configuration, `default`,
  so `build/default` stays the default build directory.
- **The current configuration is not stored in `.medit.json`**, which is
  committed and shared. It is stored per user and per project in
  `~/.config/medit/projects/state.json` (keyed by the project root), together
  with the current run target. The palette gets `select_configuration`, a
  list popup like the locator, and the status line shows the configuration
  name when there is more than one.
- `ProjectSettings::load` resolves the layers into the same flat fields as
  today, so the rest of medit reads one resolved struct.
  `settingValue()`/`writeSetting()` get a configuration name, so that the
  settings window can read and write one configuration's object.

### Settings window

- The tabs become **Configuration: name → Project → Global**; Tab cycles
  through them. The Configuration tab shows only `perConfiguration`
  settings. Its notes say "configuration", "project", "global" or
  "default", as the existing notes do.
- Path and command fields show the expanded value on the description line
  (`→ /home/.../build/default`), and mark unknown variable names.
- A configuration loaded from CMake presets is read-only in the window: the
  presets file is the source of truth. Its values can be overridden in
  `.medit.json` under the same configuration name.

## Compatibility

Today `run` starts in the project root. If it moved to `${WORKING_DIR}`,
an existing `"run": "cd build/default ; ./medit"` would run in
`build/default` and fail with `cd: build/default: No such file`.

Proposal: `build`, `configure` and `test` run in `${PROJECT_DIR}`. `run` runs
in `${WORKING_DIR}` only when the project does not set `run` itself, or sets
`working_dir`. A project that keeps its old `run` line keeps today's
behaviour. `debug.working_dir` keeps its meaning (relative to the root).
Only its default changes, from the root to `${WORKING_DIR}`.

## Plan

Each step is a separate commit with tests:

1. `Variables` with `expand`, nesting, the `$${` escape, cycles and unknown
   names. Unit tests only.
2. The "Paths" settings, `variables`, and expansion in `build`, `run` and
   `debug`. A `working_dir` for `run` (see Compatibility) that is created if
   missing.
3. `configure` and `test` commands and the new CMake defaults, replacing
   `guessBuildCommand()`. Palette entries for `configure` and `test`.
4. `configurations`, `perConfiguration`, the per-user state file and
   `select_configuration`.
5. The Configuration tab in the settings window, with the expanded values.
6. clangd uses `${BUILD_DIR}/compile_commands.json` when it exists, instead
   of the recursive search (a separate fix, but it needs `BUILD_DIR`).

## Questions for the operator

1. Upper-case names (`${BUILD_DIR}`, as you wrote) or lower case
   (`${build_dir}`, like the setting keys)? The proposal uses upper case.
2. Is the compatibility rule for `run` wanted, or should `run` simply move to
   `${WORKING_DIR}`, with medit's own `.medit.json` updated?
3. Should configurations also be possible in the global file, for example a
   personal "asan" configuration for every project? The proposal says no,
   for now.
4. Should a per-user file next to the project (`.medit.user.json`, not
   committed) be a fourth layer, or is the state file in
   `~/.config/medit/projects/` enough?
