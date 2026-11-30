# Design: tabs in the console

Status: steps 1 and 2 are done. The bar is on the line above the console
(where a drag resizes it), so the console keeps its rows.

## Goals

1. The console shows one output at a time, chosen with tabs above it, as in
   Qt Creator: a build's output is not mixed with the program's output or
   the language server's messages.
2. A tab that gets new output while it is hidden shows it, without taking
   the view away from what you are reading.
3. Later, terminals open as tabs in the same bar.

## Today

- Each window has one console: an `Editor` on a buffer, below the editors.
- `Console::run` (build, run, other commands) writes a command's output
  into that buffer.
- medit's own messages reach it through the log: everything but the
  `server` channel (`subscribeToLog` / `printToAllLogs`).

## Tabs

| Tab | What | From |
|---|---|---|
| Build | Build commands | `Console` with the `build` channel |
| Application | The program run with run (F5), its stdout and stderr | `Console` with the `application` channel |
| medit | medit's own messages and errors | the `editor`, `stdout` and `stderr` channels |
| LSP | Language servers | `lsp` |
| Git | Git commands that print | `git` |
| Debugger | gdb | `debugger` |
| Server | Who connected, refused versions (when serving) | `server` |

- A tab is shown only once it has had output. Build and medit are always
  shown.
- Each tab is a buffer of its own. A tab's channels are a filter on the log
  (`docs/logging-design.md`), so a plugin can add a tab with a channel of its
  own.
- The tabs are per window, so each user of a shared session has their own.

## Which tab is shown

- **Starting a command** (build, run) shows its tab. You asked for it, so the
  view may change.
- **Output in a hidden tab** does not switch to it. The tab's name gets a mark
  instead: `•` for new output, and in the error colour when there was an
  error. The mark goes when the tab is shown.
- **An error from medit** shows the console, as now, but on its own tab only
  if no command is running. Otherwise only the medit tab is marked.
- **A finished build** with errors stays on Build. The errors are in the
  sign column and F8 as today.

## The bar

```
 ─ Build ─ Application• ─ medit ─ LSP• ──────────────────────────────
```

- It is one row at the top of the console. The current tab is in the
  standard colour, the others dimmed.
- **Mouse:** a click on a tab shows it; a drag elsewhere on the line resizes
  the console, as before. (A `✕` to hide it is left for later.)
- **Keys**, with the console focused (F6 or a click): Ctrl+PageDown and
  Ctrl+PageUp go to the next and previous tab.
- **Commands:** `console_next_tab`, `console_previous_tab` and
  `console_tab <name>`, in the palette.

## Later: terminals

A terminal is another kind of tab. It has a screen of its own instead of a
buffer, and takes the keys while it is focused. The bar and the commands are
the same, and `new_terminal` adds a tab. This needs a terminal emulator view,
which is a project of its own (the todo's built-in terminal).

## Steps

| Step | What | Test |
|---|---|---|
| 1 | Tabs as buffers in `MainWindow`'s console; the bar drawn; channels to tabs; `Console` with a channel | Build output goes to Build, run's to Application, `logError` to medit |
| 2 | Marks for new output and errors; the commands and keys; clicks | Output in a hidden tab marks it without switching; Ctrl+PageDown switches |
| later | Terminals as tabs | |
