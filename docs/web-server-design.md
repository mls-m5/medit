# Design: medit as a server with thin clients in the browser

Status: steps 1–4 of stage 1 are done, with the token and origin checks of
step 5. Next: relative addresses behind a proxy (checked by hand only), and
reconnecting.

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
| Undo | One history per buffer, shared | Undo takes back someone else's edit |
| Others | Not shown | You cannot see where others are |
| Protocol | No version | A mismatched client fails in odd ways |

## Stage 1: a thin client in the browser

### 1. A thin client in the terminal (done)

`--cli` and `--gui` choose the screen (`Settings::terminal`). `--connect` and
`--host` choose the connection, in either order. `medit --connect tcp --cli`
gives an `NCursesScreen` under `DeserializeScreen`, and without a display the
thin client uses the terminal anyway. This lets the whole path be tested
without a display, in `tmux`.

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
- **Quit:** in a server, quitting closes your own session. The server stops
  when the last person leaves (see "When the session ends" in
  `docs/collaboration-design.md`) or on a signal.
- **Clipboard:** the server never waits for the client.
  - Copying sends `set/clipboard` as today.
  - The client's paste arrives as a `PasteEvent`, as the canvas screen already
    does.
  - `clipboardData()` on a remote screen returns the user's last copy, which is
    kept on the server.
- **Version:** both sides start with a hello carrying the version. See
  `docs/version-design.md`.

### Step 2 so far

Written and tested, but not committed:

- **`TcpConnection`:**
  - a writing thread with a queue, so the editor never waits for the network;
  - the connection is closed when more than 16 MB wait to be sent;
  - a close notice (`IConnection::onClose`);
  - the destructor no longer waits for its own thread.
- **`TcpServer`:**
  - listens on `--addr` (localhost by default);
  - closes every connection when it stops;
  - no longer crashes when it stops before anyone connected.
- **Users:**
  - quitting ends your own session (`MainWindow::onQuit`), and a dropped
    connection removes its user;
  - medit stops when the last user has left: at once when they quit, after
    `--linger` (300 s) when the connection dropped, and never with
    `--keep-running`;
  - tasks queued for a user who has gone do nothing.
- **`SerializeScreen`:**
  - a message from a client that can't be read is dropped instead of ending
    the server;
  - no event reaches a user after it unsubscribed;
  - reading the clipboard waits at most a second, and otherwise gives the
    last copy;
  - a `hello` with a protocol number is sent first. It becomes the version in
    `docs/version-design.md`.
- **Server messages:** they go to the terminal through `serverLog` (`fputs` to
  stderr). This becomes the `server` channel in `docs/logging-design.md`.

Found and fixed on the way (committed): a `BufferView` kept listening to its
buffer after it was destroyed. Closing a window while another still showed
the buffer then crashed on the next edit.

Tested in tmux: two thin clients, one quits and the other goes on; the other
is killed and the server stops after `--linger`.

### 3. A WebSocket server with Boost.Beast (done)

Done as `src/remote/webserver.{h,cpp}`:
- `medit --host web [--port P] [--socket PATH] [--web-root DIR] [--token T]`;
- one thread runs every connection asynchronously, as Beast does not allow a
  read and a write on one stream from two threads;
- `/ws?token=...` is checked in constant time; another page's `Origin` is
  refused;
- files are served from `--web-root` only, without `..`;
- a Unix socket is for its owner only.

The plan as first written:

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

### 4. The client in the browser (done)

Done as `src/webclient/webclient.cpp` and `web/client.html`. The `medit-client`
target builds into `build/emscripten/client`; see `docs/build.md`. The page
connects to `ws` next to itself, so it also works under a proxy's path.

The plan as first written:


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
- **The internet:** to open a session to the internet for a while with a long
  password, see `docs/collaboration-design.md`.
- **What a session can do:** anyone who has the token can run the console,
  build commands and write files as the server's user. The docs say so plainly.

## Stage 2: working together

See `docs/collaboration-design.md`:
- users;
- others' cursors;
- following;
- undo per user;
- what is shared;
- when the session ends;
- opening a session to the internet with a password.

## Stage 3, later: latency

First measure the time from key to drawn change over a real link. If it is
too slow, the first step is local echo in the client: show typed characters at
once in the client's grid, then let the next frame correct them. Edits made on
the client itself (operational transformation or a CRDT) are only worth it if
local echo is not enough.

## Steps

| Step | What | Test |
|---|---|---|
| 1 | Thin client with `--cli` (done) | Run `--host tcp` and `--connect tcp --cli` in tmux |
| 2 | Write queue, full redraw for slow clients, disconnect, quit, clipboard, version | Unit tests with a fake connection; drop a client mid-session |
| 3 | `--host web` with Beast: HTTP files and `/ws` | A test client that opens a WebSocket and reads frames |
| 4 | `medit-client` wasm target and page | Playwright against a local server: type, take a screenshot |
| 5 | Address, token and origin checks; docs | A connection without a token, or with the wrong origin, is refused |
