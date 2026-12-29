# medit help

medit is a code editor for the terminal, its own window and the browser.
Ctrl+P opens the command palette: every command is there, with its key.

## Modes

medit starts in vim mode. `i` (or `a`, `o`) starts typing, Escape stops;
`dd`, `ciw`, `.`, `u`, counts, registers, visual mode (`v`, `V`) and the rest
work as in vim. `/` and `?` search, `n` and `N` go on.

Human mode is the other way: typing types, as in an ordinary editor.
`switch vim mode` in the palette switches between them (and remembers it),
or the setting `keymap` ("vim" or "human").

medit's shortcuts work in both modes.

## Files

- Ctrl+O: open a file by its name (quick open).
- F3: the file tree; F6 moves between it and the editor.
- Ctrl+Tab, Ctrl+Shift+Tab: the next and previous open file.
- Ctrl+S: save. Files are saved by themselves a moment after the last edit
  (`autosave`).
- Ctrl+N: a new file. Ctrl+W: close it.
- Alt+Left, Alt+Right: back and forward to where you were.

## Editing

- Ctrl+Z, Ctrl+Y: undo, redo. Ctrl+C, Ctrl+X, Ctrl+V: copy, cut, paste.
- Ctrl+A: select all. Tab and Shift+Tab indent a selection.
- Ctrl+7: comment lines. Ctrl+L: toggle a `- [ ]` checkbox.
- Ctrl+Space: complete. Ctrl+R: rename (with a language server).
- With a language server: F1 shows what is under the cursor, typing a
  call shows its signature (Esc hides them), Alt+Enter lists the fixes and
  refactorings at the cursor, and "format document" in the palette formats
  the file.

## Search

- Ctrl+F: find in the file, as you type. Ctrl+H: replace.
- Alt+F: find in all the project's files; Enter on a result opens it.
- F8, Shift+F8: the next and previous match, result or error.
- F12: where the word under the cursor is used. F2: go to its definition.

## Building and running

- Ctrl+B: build. F5: run in the debugger, Ctrl+F5: run.
- F9: a breakpoint. F10, F11: step.
- `configure`, `select configuration` and `select target` in the palette.

## Settings

`settings` in the palette: the project's (`.medit.json`) and, with Tab,
your own for every project. Among them: `tab_width`, `keymap`,
`column_limit`, `autosave`, `git_blame`, `signs`.

## Sharing

`share` in the palette lets others into this medit from a browser: the
address is shown and copied, and you are asked before each person comes
in. `stop_sharing` ends it. It needs `web_root` in the settings (and, to
reach it from elsewhere, the `share_` settings for an ssh tunnel). Each
person has their own windows, cursor and vim or human mode. Guests reach
only the project's files and the folders in `share_allowed_paths`; the
Sharing settings are yours, read from your own settings only.

## In the browser

There medit has a file system of its own, in memory, gone when the page
closes. What needs another program (building, git, language servers) is
not there. The browser keeps some keys for itself (Ctrl+W, Ctrl+T,
Ctrl+N): their commands are in the palette.
