# Design: medit on any page

Status: proposed.

## Goals

1. A page includes one script and makes editors where it wants them, with
   their settings. Each editor is a small medit: no sidebar or console unless
   asked for.
2. The page gets the result: the text when it is saved, and as it changes.
3. An editor can be locked to its own document: nothing else can be opened
   in it.
4. An example page on GitHub Pages shows several editors, and the same works
   on any site (the author's home page).

Non-goals for now: npm packaging, themes made by the page, editing files on
the user's disk.

## The page's side

```html
<script src="https://mls-m5.github.io/medit/embed/medit-embed.js"></script>
<div id="a" style="height: 300px"></div>

<script>
  const editor = await medit.create(document.getElementById("a"), {
      path: "main.cpp",        // the name, also for the highlighting
      text: "int main() {}",
      keymap: "human",         // or "vim"
  });
  editor.text();                  // the text now
  editor.text("new text");        // replaces it (one undo step)
  editor.onChange((text) => …);   // while typing, at most every 300 ms
  editor.onSave((text) => …);     // Ctrl+S (and :w)
  editor.focus();
  editor.destroy();               // gone, its canvas removed
</script>
```

`medit.create` returns a promise: the first call loads medit (the wasm), and
later calls reuse it.

### Options

| Option | Default | What |
|---|---|---|
| `path` | `"untitled.txt"` | The document's name; decides the highlighting |
| `text` | `""` | The starting text |
| `keymap` | `"human"` | `"vim"` or `"human"`; the user can still switch unless `lockKeymap` |
| `lockKeymap` | `false` | No switching |
| `ownDocument` | `true` | Locked to its own document: no opening other files, no file tree, no locator, no find in project, no save as |
| `share` | `false` | Editors with the same `path` and `share: true` show the same buffer, with each other's cursors |
| `readOnly` | `false` | Can be read, selected and copied, not changed |
| `lineNumbers` | `true` | |
| `statusLine` | `true` | The bottom row (mode, position) |
| `palette` | `true` | Ctrl+P; with `ownDocument`, only commands for this document |
| `sidebar` | `false` | The file tree |
| `console` | `false` | The console and its tabs |
| `welcome` | `false` | The start screen when the text is empty |

The defaults are for a small editor on a page: one document, human keys, a
status line and the palette, nothing else. The example page shows how to
turn the rest on.

## How it is built

- **One medit per page.** `medit-embed.js` loads medit as a module
  (emscripten's `MODULARIZE`) on the first `create`. Each editor is a window
  of its own in it: a `MainWindow` on a `CanvasScreen` on its own canvas. The
  windows share the core, as the users of a shared session do, so `share` is
  that: the same buffer in two windows, each with its own cursor.
- **The canvas screen per editor.** Today `CanvasScreen` finds `#canvas`,
  `#medit-input` and `Module.meditPaste` on the page. Each one gets its own
  canvas, hidden text field and paste instead, given to it at creation.
- **One main loop for all of them**, as `main.cpp` already steps every user.
- **The interface is written once in C++** (embind): make and destroy a
  window with its options, get and set its text, and register the change and
  save callbacks. `medit-embed.js` is a thin layer around it.
- **The window's options** are fields on `MainWindow`: what it shows (sidebar,
  console, status line, line numbers, palette) and what it allows
  (`ownDocument`, `readOnly`, `lockKeymap`). `ownDocument` refuses opening
  other files in the same places a guest of a shared session is limited
  (`MainWindow::mayUse`), and hides the commands that open files.
- **Saving** in an embedded editor writes nothing anywhere: it calls
  `onSave` with the text. Autosave is off.
- **Files next to the script.** The wasm and the rest are fetched relative to
  `medit-embed.js`'s own address (`document.currentScript`), so the script
  can be served from anywhere.
- **Size.** The canvas renderer needs no fonts and the embedded build needs
  no demo project, so it is smaller than the full page: about 430 kB wasm,
  as the thin client is now, plus the editor (to be measured).

## In an iframe

For a page that keeps medit apart (another origin), the same functions
through `postMessage`, as a second, thinner layer:

- **From the page:** `medit:open {path, text}`, `medit:get {path}`,
  `medit:text {path, text}`.
- **From medit:** `medit:ready`, `medit:changed {path, text}`,
  `medit:saved {path, text}`.
- medit answers only a parent named in its address (`?parent=https://…`),
  checks `event.origin` against it, and sends only to it, never to `"*"`.
  Without `parent` it does none of this.

## Serving it

- **GitHub Pages** (`mls-m5.github.io/medit/embed/`) is fine for the example
  page and one's own site. It has soft limits (about 100 GB a month) and is
  not meant as a CDN for other people's sites.
- For wider use: jsDelivr serves a tagged release straight from the
  repository (`cdn.jsdelivr.net/gh/mls-m5/medit@v0.2.0/…`) with fixed
  versions. Releases then publish the embed files with the tag.

## The example page

`web/embed-example.html`, published with the site as `embed/index.html`:

1. A small human-mode editor with `onChange` showing the text below it.
2. A vim editor with `onSave` showing what was saved.
3. Two editors with `share: true` on the same path, side by side.
4. A read-only one.

## Steps

| Step | What | Test |
|---|---|---|
| 1 | `CanvasScreen` per canvas (its own text field and paste); several windows in one page | Playwright: two canvases, typing in each goes to its own |
| 2 | The window's options (shown parts, `ownDocument`, `readOnly`, `lockKeymap`) | Unit tests: an `ownDocument` window refuses `open`; a read-only one refuses edits |
| 3 | The embind interface and `medit-embed.js` (create, text, onChange, onSave, destroy) | Playwright on the example page |
| 4 | The embedded build (`MODULARIZE`, no fonts or demo) and the example page on Pages | The page works from github.io |
| 5 | The iframe layer (`postMessage`, `parent`) | Playwright: a parent on another port gets `medit:saved`; one not named gets nothing |
| later | jsDelivr releases | |

## Open questions

- Should `onChange` give the whole text each time, or only say that it
  changed (with `text()` to read it)? The whole text is simplest for small
  documents. For large ones, only a signal is better. The proposal is the
  whole text, at most every 300 ms.
- Which commands does the palette keep with `ownDocument`: editing, search,
  vim or human, undo; not opening, building, git, sharing?
