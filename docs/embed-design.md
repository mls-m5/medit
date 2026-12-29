# Design: medit on any page

Status: steps 1 to 4 are done (`src/embed`, `web/embed`; the example page
is published with the site as `embed/`). Not yet: the iframe layer (step 5),
and a build without SDL (the module is 2.1 MB of wasm, SDL included).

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
  editor.onSave((text) => …);     // Ctrl+S
  editor.focus();
  editor.destroy();               // gone, its canvas removed
  editor.setDiagnostics([{line: 3, column: 5, severity: "error",
                          message: "expected ';'"}]);
  editor.goto(3, 5);              // the cursor there, scrolled into view
  editor.keymap("vim");           // or "human"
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
| `palette` | `true` | Ctrl+P; with `ownDocument`, only commands for this document. `false`: none, and Ctrl+P goes to the browser |
| `sidebar` | `false` | The file tree |
| `console` | `false` | The console and its tabs |
| `welcome` | `false` | The start screen when the text is empty |

The defaults are for a small editor on a page: one document, human keys, a
status line and the palette, nothing else. The example page shows how to
turn the rest on.

### Diagnostics and going to a line

A page that checks the text itself (a compiler running in the page, a
server) shows what it found in the editor, as a language server's
diagnostics are shown: `setDiagnostics(list)` replaces the ones it gave
before, `[]` clears them. Each item is `{line, column, endLine, endColumn,
severity, message}` with lines and columns from 1, as compilers print them;
`endLine`/`endColumn` may be left out (one character), `severity` is
`"error"` (the default), `"warning"` or `"note"`. They are published under
the source `page` (`src/embed/pagediagnostics.h`), not through the buffer's
change signal, so they do not call `onChange`. They stay where they were
when the text changes, until the page gives new ones.

`goto(line, column)` moves the cursor (fitted into the text) and scrolls it
into view, for a click on a diagnostic in the page. `keymap(name)` switches
between `"human"` and `"vim"` as the option does at creation.

### Language servers the page runs

A page can run a language server itself (compiled to WebAssembly, in a
worker) and let medit's own client talk to it: diagnostics, completion,
hover (F1), signature help, go to definition, references, renaming,
semantic tokens and formatting ("format document") then work as with a
server medit starts natively. The page passes the messages along:

```js
const worker = new Worker("server-worker.js");
const server = await medit.languageServer({
    extensions: [".msp"],        // the files it is for
    name: "matsprakd",           // its diagnostics' source
    languageId: "matsprak",      // textDocument/didOpen's languageId
    send: (text) => worker.postMessage(text), // each message's JSON
});
worker.onmessage = (event) => server.receive(event.data);
```

Before the editors of those files are made: medit asks for a server when
a file opens. Positions are in characters (the client asks for the
`utf-32` position encoding). medit sends `initialize` and does not wait
for its answer; the server is expected to handle messages in order.

### An editor in an IDE-like page

A page that shows one file at a time in one editor, with its own tabs,
terminal and file tree, makes an editor per file (`destroy` closes the
document; the next editor of the same path starts from its own text)
and uses:

- `path`: an absolute path is kept as it is (in medit's memory), so a
  language server gets the page's names for its files.
- `onOpen(({path, line, column}) => ...)`: with `ownDocument`, a file
  the editor would open (go to definition into another file) goes to the
  page instead of being refused.
- `onEscape(f)`: to leave the editor, `f({reason, keymap})`. `reason` is
  `"escape"`, Escape with nothing to cancel, with human keys only (in vim's
  normal mode Escape is pressed all the time, so it never leaves there), or
  `"quit"`: the quit command (the palette, or Ctrl+W with nothing else to
  close), the way out with vim keys. `keymap()` without an argument gives
  the keymap now, as the user may have switched it.
- `cursor()`: `{line, column}` from 1, as for `goto`.
- `command(name)`: a command by name, as from the palette
  (`"format_document"`, `"hover"`, `"goto_definition"`), for the page's
  own shortcuts; false if there is none.
- `screen()`: the rows as drawn, as text, for the page's tests.

The canvas is measured again when its element changes size
(`ResizeObserver`), not only when the window does.

## Examples

### The least: an editor in a page

```html
<div id="editor" style="height: 20em"></div>
<script src="https://mls-m5.github.io/medit/embed/medit-embed.js"></script>
<script>
  medit.create(document.getElementById("editor"), {
      path: "hello.py",
      text: "print('hello')\n",
  });
</script>
```

### Instead of a textarea in a form

The text goes with the form, kept in a hidden field as one types:

```html
<form method="post" action="/snippets">
  <input type="hidden" name="code" id="code">
  <div id="editor" style="height: 15em"></div>
  <button>Save</button>
</form>
<script>
  const field = document.getElementById("code");
  medit.create(document.getElementById("editor"), {path: "snippet.cpp"})
      .then((editor) => {
          editor.onChange((text) => { field.value = text; });
      });
</script>
```

### Saving to a server with Ctrl+S

```js
const editor = await medit.create(element, {
    path: "notes.md",
    text: await (await fetch("/api/notes")).text(),
    keymap: "vim",
});
editor.onSave(async (text) => {
    await fetch("/api/notes", {method: "PUT", body: text});
});
```

### Two editors on one document

Both show the same buffer, with each other's cursors:

```js
const options = {path: "shared.txt", text: "write here\n", share: true};
const left = await medit.create(leftElement, options);
const right = await medit.create(rightElement, options);
// left.text() and right.text() are always the same
```

### Showing code, read-only

```js
await medit.create(element, {
    path: "example.cpp",
    text: exampleSource,
    readOnly: true,
    statusLine: false,
    palette: false,
});
```

### More of medit: the file tree and the console

```js
await medit.create(element, {
    path: "main.cpp",
    ownDocument: false, // other files may be opened
    sidebar: true,
    console: true,
    keymap: "vim",
});
```

### In a framework: made and destroyed with its component

```js
// React: one editor for the component's life
useEffect(() => {
    let editor;
    medit.create(ref.current, {path: "a.js", text: props.text})
        .then((made) => {
            editor = made;
            editor.onChange(props.onChange);
        });
    return () => editor?.destroy();
}, []);
```

### In an iframe

The page names itself as the parent; medit answers only it:

```html
<iframe id="medit" style="width: 100%; height: 20em; border: 0"
        src="https://mls-m5.github.io/medit/?fullscreen=true&parent=https://example.com">
</iframe>
<script>
  const frame = document.getElementById("medit");
  const medit = "https://mls-m5.github.io";
  window.addEventListener("message", (event) => {
      if (event.origin !== medit) {
          return;
      }
      if (event.data.type === "medit:ready") {
          frame.contentWindow.postMessage(
              {type: "medit:open", path: "main.cpp", text: "int main() {}\n"},
              medit);
      }
      if (event.data.type === "medit:saved") {
          console.log("saved", event.data.path, event.data.text);
      }
  });
</script>
```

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

## Later: the page's own files

With `ownDocument: false` and the file tree, an editor could work on a whole
project kept by the page's backend. The page would give a file system of
its own:

```js
await medit.create(element, {
    ownDocument: false,
    sidebar: true,
    fileSystem: {
        list: async (directory) => (await fetch(`/api/ls?d=${directory}`)).json(),
        read: async (path) => (await fetch(`/api/files/${path}`)).text(),
        write: async (path, text) =>
            fetch(`/api/files/${path}`, {method: "PUT", body: text}),
    },
});
```

In medit it would be an `IFileSystem` that calls these functions. The
difficulty: `IFileSystem` is synchronous and `fetch` is not. Either
emscripten's Asyncify (bigger and slower code), or the files are listed and
read into memory first and written back after each save. The second is
simpler and enough for small projects.

The examples do not depend on any framework: `medit-embed.js` is plain
JavaScript. The React one only shows where `create` and `destroy` go in a
component's life.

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

## Decided

- `onChange` gives the whole text, at most every 300 ms.
- With `ownDocument`, the palette keeps editing, search and replace, vim or
  human, undo and help; not opening files, building, running, git or
  sharing.
- The palette is on by default (it is how one finds the rest), and
  `palette: false` turns it off.
