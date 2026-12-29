# Design: completion that says more, its edits, and fixes on Alt+Enter

Status: done (18839f1, 0492240, eab7c21). Tried with clangd 14.

Three steps for C++ (clangd) and other language servers:

1. The completion list says what each entry is.
2. Choosing an entry makes all of the server's edit, not only the text after
   the word.
3. Alt+Enter lists the server's fixes and refactorings at the cursor.

## 1. The completion list

Today a row is the label, five spaces and the detail: `length() const     int`
and `x     int` do not line up, and nothing says what kind of name it is.

A row is now three columns:

```
┌──────────────────────────────────┐
│ fn  length() const          int  │
│ var x                       int  │
│ cls Point                        │
│ ns  std                          │
└──────────────────────────────────┘
```

- **Its kind**, three letters from the item's `kind` (`fn` function or
  method, `var` variable or field, `cls` class or struct, `enm` enum, `ns`
  namespace, `kw` keyword, `mac` macro, `typ` type parameter, `snp`
  snippet, `fil` file, `mod` module): coloured as the highlighting colours
  such a name (Palette::type for `cls`, Palette::identifier for `fn`...).
- **The label**, without clangd's leading space or bullet (`•` means it
  also adds an `#include`, shown as `+<vector>` in the third column).
- **The detail**, dimmed, in a column after the longest label: the type or
  the return type. Cut at the editor's edge rather than widening the list
  past it.

The kinds come from `ICompletionSource::CompletionItem::kind` (empty for
sources that have none: the row then has no first column).

## 2. The whole edit

clangd's items often replace more than the word typed:

- after `q.` on a pointer, `length` comes as `->length` replacing the `.`
  (`textEdit` whose range starts at the dot). clangd sends these only to a
  client that says `completion.editsNearCursor: true`, which medit now does;
- a name from a header not yet included comes with an `#include` in
  `additionalTextEdits`, near the top of the file.

`CompletionItem` keeps the range (`std::optional`, given or not) and the
additional edits. Choosing an item then:

- with a range: replaces from the range's start to the cursor (the user may
  have typed on since the request; the range ends where it was) with the
  text;
- without: as now (the text after the word, or the word replaced);
- then the additional edits, from the last to the first so that earlier
  positions stay right. They are before the word, so the cursor is moved
  down by the lines they add.

Each edit is one undo step (the text, each additional edit), fewer than
the character a step of before.

## 3. Alt+Enter: fixes and refactorings

`code_actions` (Alt+Enter, and in the palette) asks the server for
`textDocument/codeAction` at the cursor (the selection, if any), with the
diagnostics medit shows on those lines from that server, as clangd finds
its fixes by them. The answer is shown with `MainWindow::showChoice`:

```
┌─ Fixes ───────────────────────────────┐
│ change '.' to '->'          ★ quickfix │
│ Extract to variable           refactor │
└───────────────────────────────────────┘
```

The preferred one (`isPreferred`) first with ★; quick fixes before
refactorings. Choosing one:

- with an `edit` (a WorkspaceEdit: `changes` or `documentChanges`): applied
  through `Changes`, as renaming does, but without saving the files (a
  fix is an edit like any other);
- with a `command` (clangd's refactorings, `clangd.applyTweak`): sent as
  `workspace/executeCommand`; the server then asks medit to make the edit
  with `workspace/applyEdit`, which medit applies the same way and answers
  (`{"applied": true}`). lsp-client gets a way to answer a server's
  request for this.

Nothing at the cursor: "no fixes here" in the status line.

## Tests

- `lsptext`: a completion item's JSON to a CompletionItem (kind, label,
  range, additional edits); a code action list's JSON to rows and Changes.
- The completion rows' columns (CompleteView, with an item of each kind).
- Applying an item with a range and an additional edit to a buffer.
- With clangd: `q.le` + Enter gives `q->length`, Alt+Enter on `q.length`
  lists and applies "change '.' to '->'" (tmux, by hand).

## Not now

- The documentation of the selected entry beside the list.
- Snippet fields (`${1:x}`) as places to jump between; they are removed as
  now.
- Code actions as one types (a light bulb in the sign column).
