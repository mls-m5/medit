# medit in the browser

This is medit, a code editor written in C++, compiled to WebAssembly with
emscripten. It runs entirely in your browser: the files here live in a
file system in memory and are gone when you close the page.

## Try it

- It starts in vim's normal mode: `i` to type, Escape to stop.
  `dd`, `ciw`, `.`, `u` and the rest work as in vim.
- Ctrl+P: the command palette.
- F3: the file tree. Ctrl+Tab: the next open file.
- `/` searches, `n` goes on. Alt+F: find in all the files here.
- Ctrl+L on a line: a checkbox.

- [ ] Write a line here
- [x] Open medit in a browser

Some keys are taken by the browser (Ctrl+W, Ctrl+T, Ctrl+N); their commands
are in the palette.

The source is at https://github.com/mls-m5/medit
