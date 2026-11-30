# medit in the browser

This is medit, a code editor written in C++, compiled to WebAssembly with
emscripten. It runs entirely in your browser: the files here live in a
file system in memory and are gone when you close the page. medit's own
source is in the `medit` folder (F3 shows the tree).

## Modes

medit starts in vim mode: `i` to type, Escape to stop. `dd`, `ciw`, `.`, `u`
and the rest work as in vim.

Not a vim user? Ctrl+P, then `switch vim mode`: human mode, where typing
types as in any other editor. It switches back the same way.

## The keys to know

- Ctrl+P: all commands (the palette). `help` there tells more.
- Ctrl+O: open a file by its name. F3: the file tree, F6 to and from it.
- Ctrl+F: find in this file; `/` and `n` in vim mode.
- Alt+F: find in all the files. Enter on a result opens it.
- Ctrl+Tab: the next open file.
- Ctrl+L on a line: a checkbox.

- [ ] Write a line here
- [x] Open medit in a browser

Some keys are taken by the browser (Ctrl+W, Ctrl+T, Ctrl+N); their commands
are in the palette.

The source is at https://github.com/mls-m5/medit
