# Building and dependency versions

Native Linux builds need CMake 3.23 or newer, a C++20 compiler, Git submodules,
SDL2/SDL2_ttf/SDL2_image development packages, Boost.System, wide
ncurses (`ncursesw`) development headers, and PCRE2 (`libpcre2-dev`, found
with pkg-config; without it regular expressions in search use the slower
`std::regex`). `--cli` also needs a UTF-8 locale
(e.g. `C.UTF-8`) for correct terminal input and cursor placement. Initialize
submodules with `git submodule update --init --recursive` before configuring. A fresh CMake configure downloads
nlohmann/json 3.12.0; it needs network access.

`lib/json.h` is pinned to `8837881` (trailing commas in settings files are
accepted). `src/lsp-client` is no longer a submodule: its full history is merged into
this repository (subtree merge of upstream through `e66e0bb`). So is
`src/matrix-screen` (through `c82989e`); its `lib/sdlpp` is a submodule of
medit.
The GitHub Actions native build installs `libncurses-dev` and `libpcre2-dev`;
the container build uses Ubuntu 24.04 and installs the same packages. Test dependency upgrades with
a fresh build directory as well as the existing test suite.

The version (`medit --version`, e.g. `0.1.0+cdb55c2-dirty`) is the
`project(VERSION)` in the root `CMakeLists.txt` plus the commit, which
`cmake/medit-version.cmake` takes from Git at every build. Without Git it is
`unknown`. See `docs/version-design.md` for when to raise it.

Run the tests with `ctest` in the build directory. It runs `medit_tests -j`:
each test in a process of its own, as many at a time as there are hardware
threads, with the output printed in order. `test/medit_tests SUITE` runs one
suite and `test/medit_tests SUITE --case NAME` one test; without `-j`
everything runs in one process, which is the easiest to debug.

## Warnings and clang-tidy

medit's own code (everything linking `medit_common`, not `lib/`) builds with
`-Wall -Wextra -Wpedantic` and more: `-Wnon-virtual-dtor`,
`-Woverloaded-virtual`, `-Wimplicit-fallthrough`, `-Wformat=2`,
`-Wcast-align`, `-Wextra-semi`, `-Wold-style-cast`, with GCC also
`-Wsuggest-override`, `-Wduplicated-cond`, `-Wduplicated-branches`,
`-Wlogical-op`, and with Clang `-Wnull-dereference` (GCC's finds real ones
too but also many in inlined standard library code). The set is in
`medit_warnings` in `CMakeLists.txt`. `-DMEDIT_WARNINGS_AS_ERRORS=ON` adds
`-Werror`; GCC 12 still gives two false warnings inside libstdc++
(`-Wrestrict`, `-Wmaybe-uninitialized`), so it is off by default.
Not enabled yet, as they need many changes: `-Wshadow`, `-Wconversion`,
`-Wsign-conversion`, `-Wmissing-declarations`.

clang-tidy checks for bugs and unsafe code with the checks in `.clang-tidy`
(bugprone, cert, clang-analyzer, performance and a few more; not style). It
needs `clang-tidy` (and for parallel runs `run-clang-tidy`, both in the
`clang-tidy` package on Debian and Ubuntu):

- `tools/clang-tidy.sh [BUILD_DIR] [FILE...]` checks medit's sources from a
  build directory's `compile_commands.json` (default `build/tidy`,
  configured if missing).
- `tools/clang-tidy.sh --fix ...` applies the fixes it suggests, only from
  files that compile without errors; review them with `git diff`, then run
  clang-format and the tests.
- `-DMEDIT_CLANG_TIDY=ON` runs it while building, on each file compiled.

clang-tidy before 15 cannot read `std::source_location` from GCC 12's
library; `profiler.h` works around it, but the test framework's mocks do
not, so `test/tests.cpp` is only checked with a newer clang-tidy. Checks
left out on purpose are listed in `.clang-tidy`.

## The browser (emscripten)

medit builds for the browser with emscripten: the GUI screen (SDL) draws on
a canvas filling the page, with the demo project in `web/demo` and some of
medit's sources in emscripten's file system (in memory; gone when the page
closes). The page is `web/shell.html`.

```sh
git clone https://github.com/emscripten-core/emsdk.git ~/tools/emsdk
~/tools/emsdk/emsdk install 7.0.1 && ~/tools/emsdk/emsdk activate 7.0.1
source ~/tools/emsdk/emsdk_env.sh
emcmake cmake -S . -B build/emscripten -DCMAKE_BUILD_TYPE=Release
cmake --build build/emscripten --target medit
tools/web-site.sh build/emscripten build/site
python3 -m http.server -d build/site 8000   # http://localhost:8000/
```

The font is JetBrains Mono (`data/JetBrainsMono`, and `web/fonts` for the
canvas renderer, both with its licence, SIL OFL 1.1). The GUI draws
characters it lacks from DejaVu Sans Mono (`data/DejaVu`, with its licence):
arrows, box drawing, Greek, symbols. Not Chinese or Japanese.

The page shows medit in a box in the middle; embedded in an `<iframe>` it
fills the frame. Options in the address:

- `?file=/demo/medit/src/main.cpp` opens that file (default
  `/demo/welcome.md`); `?file=` opens none, so the start screen shows.
- `?vim=false` starts in human mode (`--keymap human`).
- `?welcome=false` / `true`: the start screen (`--no-welcome`); off when
  embedded.
- `?fullscreen=true`: the whole window, as when embedded.
- `?source=false` / `true`: medit's own source under `/demo/medit`, a
  package of its own (`medit-source.data`); off when embedded.
- `?renderer=sdl`: draw with SDL (SDL_ttf and a glyph atlas) instead of the
  browser's own text drawing (the canvas renderer, the default).

The GitHub Actions workflow `.github/workflows/emscripten.yml` builds it on
every push and publishes it on GitHub Pages from `main` (the repository's
Settings > Pages must have "GitHub Actions" as its source).

### The thin client: a browser on a medit server

`medit --host web` serves medit to browsers: the editor runs in the server,
and the page only draws what it sends (docs/web-server-design.md). The page
is its own small target, `medit-client` (about 0.5 MB), built with emscripten
into `build/emscripten/client`:

```sh
cmake --build build/emscripten --target medit-client
build/default/medit --host web --web-root build/emscripten/client
# medit: open http://localhost:4304/?token=...
```

It listens on localhost only, with a new random token each run (`--token`
to choose one).

From a running medit, `share` (in the palette) serves it the same way, and
asks you before letting each person in. It needs the setting `web_root` (the
client's files); with `share_ssh_host`, `share_remote_socket` and `share_url`
it opens an ssh tunnel to a server whose nginx passes `share_url` on to that
socket (docs/collaboration-design.md). ssh must log in without asking (a key
or an agent). `--socket PATH` listens on a Unix socket instead, or as well
with `--port`, for a tunnel and a reverse proxy
(docs/collaboration-design.md).

In the browser there is one thread and no other processes: the job queue
and the timer run on the browser's event loop, the screen is stepped from
`emscripten_set_main_loop`. Left out: gdb, building, running, git, formatters
and the language servers medit starts natively (anything that runs a program);
a page can give a language server it runs itself, in a worker
(docs/embed-design.md "Language servers the page runs"). Saving, search,
find in project, highlighting, vim, the palette and the system clipboard
(copy, and Ctrl+V through the browser's paste event) work. Some keys belong to
the browser (Ctrl+W, Ctrl+T, Ctrl+N); their commands are in the palette.
