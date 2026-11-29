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
accepted). `lib/lsp-client` is no longer a submodule: its full history is merged into
this repository (subtree merge of upstream through `e66e0bb`).
The GitHub Actions native build installs `libncurses-dev` and `libpcre2-dev`;
the container build uses Ubuntu 24.04 and installs the same packages. Test dependency upgrades with
a fresh build directory as well as the existing test suite.

Run the tests with `ctest` in the build directory. It runs `medit_tests -j`:
each test in a process of its own, as many at a time as there are hardware
threads, with the output printed in order. `test/medit_tests SUITE` runs one
suite and `test/medit_tests SUITE --case NAME` one test; without `-j`
everything runs in one process, which is the easiest to debug.
