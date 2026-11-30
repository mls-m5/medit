# Design: logs with several streams

Status: proposed.

## Goals

1. medit's messages go to the right place: the status line, a user's console,
   the terminal the server runs in, or a file. What goes where is decided in
   one place, not where the message is written.
2. Several streams (channels), such as the server's connections, builds,
   language servers and git, that can each be shown, hidden or kept apart.
3. In a shared session, a message about one user's action reaches that user,
   not everyone.
4. Logging is safe from any thread, and never blocks the editor or calls back
   into itself.
5. Writing a message reads like C++: `log(Channel::server) << "user " << id;`.

## Today

`src/core/meditlog.{h,cpp}` and `CoreEnvironment::printToAllLogs`:

- `log(LogType, args...)` with three types: `StatusMessage`, `Info` and
  `Error`. They go to one callback: the console of every window
  (`subscribeToLog`).
- `std::cout` and `std::cerr` are redirected into that log while the core
  exists. A server that wants to write to its terminal must therefore go
  around them, as the uncommitted `serverLog` does with `fputs`.
- Messages from before the first subscriber are queued, and written to
  stdout at exit if nobody took them.

Problems:

| Part | Problem |
|---|---|
| One callback | Everything goes to every console; nothing can go only to the terminal, a file, or one user |
| `MeditLog::log` | Calls the callback with the mutex held: a callback that logs deadlocks |
| `subscribe` | Sets the callback without the mutex, and takes the lock inside the loop that empties the queue |
| Types | Info and Error say how bad, not where from. A build's output, an LSP message and medit's own errors look the same |
| `std::cout` | Third-party code writing to it ends up in the console, unlabelled |

## Concepts

### A message

```cpp
struct LogMessage {
    Channel channel;        // Where from
    Level level;            // debug, info, warning, error
    std::string text;
    std::optional<UserId> user; // About this user's action only
    std::chrono::system_clock::time_point time;
};
```

### Channels

| Channel | What |
|---|---|
| `editor` | medit's own messages and errors |
| `status` | For the status line (one line) |
| `server` | Connections, users joining and leaving, refused versions |
| `build` | Output of build and run commands |
| `lsp` | Language servers |
| `git` | Git commands |
| `debugger` | gdb |
| `stdout` / `stderr` | Anything written to `std::cout` / `std::cerr` (third-party code) |

New channels are added as needed. A channel is a name, not a type, so plugins
can add their own.

### Sinks

A sink receives the messages that match its filter (channels, lowest level,
user):

| Sink | Filter by default | Notes |
|---|---|---|
| Terminal (the process's real stderr) | `server`, plus `editor` errors, when running `--host` or without a screen | Keeps the original `std::cerr` buffer, so it is not caught by the redirection |
| A window's console | `editor`, `build`, `stdout`, `stderr`; with a user, only messages for that user or for nobody | One per user |
| A window's status line | `status`, for that user or for nobody | |
| File | Everything at `info` and above | `~/.local/state/medit/medit.log`, kept to a size; setting `log_file` |
| The log view (later) | Chosen in the view | A view with one tab per channel |

## Writing a message

```cpp
log(Channel::server) << "user " << id << " connected";
log(Channel::editor, Level::error) << "can't save " << path;
log(Channel::status).user(id) << "saved " << path.filename();
```

`log(...)` returns a small `LogLine` that collects with `<<` into a string and
sends the message when it is destroyed, at the end of the statement. For code
that wants a `std::ostream&`, `logStream(Channel::build)` gives a stream
whose lines become messages. The `std::cout` and `std::cerr` redirection uses
the same mechanism, on the `stdout` and `stderr` channels.

The existing `logInfo`, `logError` and `logStatusMessage` stay as short forms
for `editor` and `status`, so that current callers keep working while they
are moved over.

## Delivery

- **Writing a message** never waits for a sink. It takes a short lock, puts
  the message in the log, and returns.
- **Sinks on the GUI thread** (console, status line) receive the messages
  through the GUI queue. The terminal and the file are written directly, under
  the log's own lock, as they don't call back into medit.
- **No callback runs with the log's lock held.** The messages are taken out,
  the lock is released, then they are delivered, so a sink may log without a
  deadlock.
- **Before the first sink:** messages are kept, and given to each sink when it
  subscribes. At exit, those no sink took go to the terminal, as today.

The log is a member of `CoreEnvironment`, not a global, apart from a fallback
used before the core exists and after it is gone.

## Steps

| Step | What | Test |
|---|---|---|
| 1 | `LogMessage`, channels, levels, sinks with filters; `log(...) <<`; no callback under the lock; the old functions on top | A sink that logs from its callback; filters by channel, level and user |
| 2 | Terminal sink with the original stderr; the server's messages on `server` (replacing `serverLog`) | `--host` prints connections in its terminal and not in the consoles |
| 3 | Per-user console and status line in a shared session | One user's save message is not in the other's status line |
| 4 | File sink, `log_file` | |
| 5 | Build, LSP, git and debugger output on their channels | |
| later | A log view with a tab per channel | |

## Open questions

- Should a console show all channels mixed, as now, or should builds get a
  console of their own? That ties in with consoles per worktree (see
  `docs/collaboration-design.md`).
- Should the file log be on by default?
