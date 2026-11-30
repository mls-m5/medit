# Design: medit as a server with thin clients in the browser

Status: proposed. Steps 1 and 2 of the protocol work are done (see "Today").

## Goals

1. Run medit on one machine and use it from a browser on another, with the
   same editor as the native GUI: the same keys, views and look.
2. Several people in the same session. They edit the same buffers, each with
   their own windows, cursor and undo, and they can see and follow each other.
3. The client is thin: it draws what the server sends and sends input back.
   All editor logic stays in the shared C++ model and views on the server.
4. Safe defaults. A session can run commands and write files, so by default
   only the local machine can reach it, and it always needs a token.

Non-goals for now:
- offline editing in the browser;
- merging edits made without a connection;
- user accounts;
- a server that hosts many separate projects.

## Today

The server and its protocol already exist for native clients
(`medit --host tcp`, `medit --connect tcp`):

- Every connection gets its own `User` (in `main.cpp`) with its own
  `MainWindow` and `BufferedScreen` over a `SerializeScreen`.
- All users share one `CoreEnvironment`: files, buffers and the project.
- Editor cursors are `TrackedPosition`s, so they follow other people's
  edits. A test checks this.

Recent work on the protocol:

- `BufferedScreen` keeps the whole grid and sends only the rows that changed
  since the last refresh.
- `SerializeScreen` keeps draws, the cursor, the cursor style and the title
  until `refresh()`. It then sends them as one `ScreenFrame` message:

  ```json
  {"method": "frame", "value": {
      "rows": [{"x": 0, "y": 5, "text": "int a;", "styles": [[0, 3, 4], [3, 3, 1]]}],
      "cursorX": 4, "cursorY": 5, "cursorStyle": 5, "title": "a.cpp - medit"}}
  ```

  Each row is UTF-8 text with one character per cell; an empty cell (after a
  wide character) is NUL. The formats are sent as runs of
  `[first cell, cells, format]`. The title and cursor style are included only
  when they change, and a refresh with nothing new is not sent. A 60×20
  screen redrawn in full takes about 3 kB; moving the cursor down one line
  takes about 200 bytes.
- `DeserializeScreen` applies the frame to any `IScreen`.

Problems that remain:

| Part | Behavior | Problem |
|---|---|---|
| `TcpServer` | Listens on `tcp::v4()`, all interfaces; no authentication | Anyone on the network gets a shell-equivalent session |
| `TcpConnection::write` | `write_some` on the GUI thread | Can send half a message, and blocks the editor on a slow client |
| `SerializeScreen::clipboardData()` | Sends a request and waits for the answer | The GUI thread waits on the network; browsers can only read the clipboard asynchronously |
| Disconnect | The `User` stays | Its screen keeps writing to a closed socket |
| Quit | Sets the global `shouldQuit` | One user's quit stops the server for everyone |
| `thinMain` | Always `createGuiScreen()`; `--cli` and `--connect` set the same `settings.style` | No thin client in a terminal |
| Undo | One history per buffer, shared | Undo takes back someone else's edit |
| Others | Not shown | You cannot see where others are |
| Protocol | No version | A mismatched client fails in odd ways |

## Stage 1: a thin client in the browser

### 1. A thin client in the terminal

Split the settings into what to show and where it runs. `--cli` and `--gui`
choose the screen. `--connect` and `--host` choose the connection. For
example, `medit --connect tcp --cli` gives an `NCursesScreen` under
`DeserializeScreen`.

This is small, and it lets the whole path be tested without a display, in
`tmux`.

### 2. Fix the connection basics

These apply to every transport:

- **Writes:** each connection gets an outgoing queue. One I/O thread sends the
  messages with `async_write`, so the GUI thread only adds to the queue.
- **Slow clients:** frames are diffs, so they cannot simply be dropped. When a
  connection's queue passes a limit (for example 1 MB), the server empties it
  and marks the user's `BufferedScreen` to send everything again at the next
  refresh. A slow client then skips frames but always ends up in the right
  state.
- **Disconnect:** the connection reports that it closed, and the `User` is
  removed on the GUI thread.
- **Quit:** in a server, quitting closes your own session. The server stops on
  a signal (Ctrl+C in its terminal) or a `stop_server` command.
- **Clipboard:** the server never waits for the client.
  - Copying sends `set/clipboard` as today.
  - The client's paste arrives as a `PasteEvent`, as the canvas screen already
    does.
  - `clipboardData()` on a remote screen returns the user's last copy, which is
    kept on the server.
- **Version:** both sides start with `{"method": "hello", "version": 1}`. On a
  mismatch the client shows "server and client versions differ" and stops.

### 3. A WebSocket server with Boost.Beast

The command is `medit --host web [--port 8080] [--addr 127.0.0.1]`.

- One port serves both HTTP and WebSocket. Plain HTTP requests get the client
  files from a directory set at build time: `index.html`, `medit-client.js`,
  `medit-client.wasm` and the fonts. `/ws` is upgraded to a WebSocket.
- Each protocol message is one WebSocket text message, so there is no length
  prefix.
- `WebSocketConnection` implements `IConnection`. `WebServer` has the same
  `accept(callback)` as `TcpServer`, so `main.cpp` creates users the same way
  for both.
- It runs on its own `io_context` thread, using the queue from step 2.
- Boost.Beast is header-only and ships with Boost, which the TCP server
  already uses. It is not built for emscripten.

### 4. The client in the browser

The client is a new emscripten target, `medit-client`:

- a `DeserializeScreen` over the `CanvasScreen`;
- a `BrowserWebSocketConnection` (`emscripten/websocket.h`) that implements
  `IConnection`.

It has no buffers, files or highlighting, so it should be a small download
that starts quickly. The page connects to the address it was loaded from, at
`/ws?token=…`. When the connection drops it shows "disconnected" and tries
again; a new connection gets a full frame.

The current demo, all of medit in the browser, stays as it is. Both pages use
the same `CanvasScreen`, `browserKey()` and shell code.

### 5. Security

- **Address:** by default the server listens on 127.0.0.1. `--addr 0.0.0.0`
  opens it to the network, and the server then prints a warning.
- **Token:** at start the server makes a random token and prints the address
  to open, `http://localhost:8080/?token=…`. The WebSocket upgrade is refused
  without the right token. `--token-file` keeps the same token between runs.
- **Origin:** the upgrade checks the `Origin` header against the server's own
  address. This stops other pages in the same browser from connecting.
- **TLS:** use a reverse proxy (Caddy, nginx) or an SSH tunnel. The docs show
  both. medit does not do TLS itself.
- **What a session can do:** anyone who has the token can run the console,
  build commands and write files as the server's user. The docs say so plainly.

## Stage 2: working together

### Users

A user has a name and a colour. The name defaults to the client's system user
or "guest N"; the colour is picked from the palette. A `Users` registry in
`CoreEnvironment` lists who is connected, with each user's current buffer and
cursor (`TrackedPosition`).

### Others' cursors and selections

`BufferView` gets the other users' cursors in that buffer from the registry.
It draws each one as a cell in the user's colour, plus their selection. A
change in the registry asks the other users' windows to redraw. Each user's
`BufferedScreen` then sends only the changed rows.

### Following someone

The command `follow <user>` makes your current editor show that user's buffer
and scroll position, and keeps doing so as they move. Any key of your own
stops following. A list of users (a palette or a sidebar) has "follow" and
"go to" actions.

### Undo per user

This is the design we agreed on:

- Each history item records its author. Each user has their own undo and
  redo stacks of their own steps.
- **When your latest step is still the last item in the history** (always the
  case when you edit alone), undo steps back as today. Undo works exactly as
  now for one user.
- **Otherwise**, undo makes the inverse of your step and moves it through the
  later edits by others (`movePosition`, as cursors are moved). It then
  appends the result as a new edit by you. Your text comes back and theirs
  stays.
- **When the inverse touches text that someone else has since changed**, undo
  is refused with a clear message ("can't undo: Anna changed this text since").
  It does not guess.
- **Steps:** a step is everything one user did between two `markMajor` calls
  of their own. A vim insert is one step even when others' edits are
  interleaved in the history, because the step is made of that user's own
  items, not of a range of the history.
- **Format on save** stays as it is: it is part of the step of the user who
  saved.
- **Redo** is the same in reverse. Your redo stack is cleared when you make a
  new edit.

### Settings

Window layout, keymap (vim or human), theme and font size are per user. Project
settings (`.medit.json`) are shared, as they are files.

## Stage 3, later: latency

First measure the time from key to drawn change over a real link. If it is
too slow, the first step is local echo in the client: show typed characters at
once in the client's grid, then let the next frame correct them. Edits made on
the client itself (operational transformation or a CRDT) are only worth it if
local echo is not enough.

## Steps

| Step | What | Test |
|---|---|---|
| 1 | Thin client with `--cli` | Run `--host tcp` and `--connect tcp --cli` in tmux |
| 2 | Write queue, full redraw for slow clients, disconnect, quit, clipboard, version | Unit tests with a fake connection; drop a client mid-session |
| 3 | `--host web` with Beast: HTTP files and `/ws` | A test client that opens a WebSocket and reads frames |
| 4 | `medit-client` wasm target and page | Playwright against a local server: type, take a screenshot |
| 5 | Address, token and origin checks; docs | A connection without a token, or with the wrong origin, is refused |
| 6 | Users registry, others' cursors | Two clients; a screenshot shows both cursors |
| 7 | `follow` | Two clients |
| 8 | Undo per user | History tests with two authors, including a refused undo |
