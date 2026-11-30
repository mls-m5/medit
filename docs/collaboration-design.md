# Design: working together in one medit session

Status: proposed. It builds on `docs/web-server-design.md`, which covers the
server, the clients and the protocol.

## Goals

1. Several people edit the same project in the same session, from browsers or
   thin clients. Each person has their own windows, mode (vim or human),
   cursor, registers, search and undo.
2. You see where the others are (their cursors and selections, and which file
   they are in), and you can go to them or follow them.
3. Undo takes back your own steps, never someone else's.
4. Working alone stays exactly as it is today, with the same behavior and
   cost.
5. A session can be opened to the internet for a while, protected by a long
   password, and it closes when the last person leaves.

Non-goals for now:
- editing without a connection;
- accounts and permanent identities;
- voice or chat;
- several projects in one server.

## What already works

Earlier work gives a lot of this for free:

- **All edits happen on the server's GUI thread, one at a time, in one shared
  `Buffer`.** No two edits are ever concurrent, so the text needs no
  operational transformation or CRDT. The only place where "who did what"
  matters is undo.
- **Every connection is a `User` with its own `MainWindow`**, sharing one
  `CoreEnvironment`, and every `MainWindow` has its own `LocalEnvironment`.
  Each person therefore already has their own windows, editors, keymap
  override and registers (`LocalEnvironment::_registers`).
- **Cursors and selection anchors are `TrackedPosition`s**, so they follow
  everyone's edits. A test checks that another editor's cursor follows edits
  to its buffer.
- **Every user's screen is redrawn after each batch of events** (the loop in
  `main.cpp`), and `BufferedScreen` sends only the rows that changed. When
  Anna types, Bo's screen gets just the changed rows, so drawing others'
  cursors costs little.
- **Autosave is on by default.** It matters when the last person leaves.

## Users

A `Users` registry in `CoreEnvironment` keeps one entry per connected person:

```cpp
struct UserInfo {
    UserId id;           // Unique in this run; never reused
    std::string name;    // "Anna"; from the client, else "guest 2"
    int colour;          // An index into the users' colours
    MainWindow *window;  // Their current editor, buffer, cursor, selection
};
```

- **Joining:** the client's hello message carries a name. The browser asks
  for it once and keeps it in `localStorage`, and the thin client uses the
  system user name. Names don't have to be unique; colours make people apart.
- **Join and leave notices:** "Anna joined" and "Anna left" appear in
  everyone's status line for a moment and stay in the console log.
- **Local users:** the user at the server's own screen (a normal `medit` that
  starts sharing) is a user like the others.

### Colours

A user's colour needs two styles: their cursor (a strong background) and
their selection (a faint background). Users get pairs of styles from
`Palette::firstFree` on. The colours are chosen to be told apart on both dark
and light themes, and they cycle after about eight users.

The palette is sent to each client, so the terminal thin client gets them
too. With only 8 or 16 colours, the cursor is shown inverted in the nearest
colour.

## Seeing each other

### Cursors and selections in the text

`BufferView::draw` asks the registry for the other users whose current editor
shows the same buffer. For each of them it draws:

- their cursor as one cell in their cursor style, also in normal mode, also
  past the end of a line;
- their selection in their selection style, using the existing `drawSpecial`.
  Your own selection and cursor are drawn last, on top.

Their name is shown at the right end of the line their cursor is on, in their
colour (`◂ Anna`), when that part of the line is empty. The setting
`show_user_names` can turn it off.

A person whose current editor is somewhere else in the same buffer does not
change what you see, apart from their cursor appearing when it scrolls into
view.

### Where everyone is

- **The status line:** it gets one small coloured mark per other user (their
  initial). Clicking a mark goes to that user.
- **The command `users`:** a list like the palette, with each user's name,
  file and line, plus "you". Enter goes to the user; Ctrl+Enter, or the
  `follow` command, follows them.
- **The file tree:** it shows the initials of the users that have a file open
  in its current editor, next to the file's name.

### Going to and following someone

- **`goto_user <name>`:** opens their buffer in your current editor, with
  your cursor at theirs. Your cursor is yours; it only starts at theirs.
- **`follow <name>`:** after every frame, your current editor shows their
  current buffer and keeps their cursor in view.
  - When your windows have the same size, you also get their scroll position,
    so you see the same lines.
  - Your status line shows "following Anna".
  - Any key of your own, apart from scrolling, stops following, and so does
    Escape.
  - Following doesn't move your cursor, so when you stop you are where you
    were in that buffer.

Following is per editor, not per window layout. You don't get their splits,
only what their current editor shows.

## Undo per user

### History

`History::Item` gets an `author` (a `UserId`). Edits that nobody typed, such
as reload and merge from disk, have no author and count as someone else's for
everyone.

Each user has their own **steps** in each buffer's history:

- A step is the items one user made between two of their own `markMajor`
  calls. `markMajor` takes the user and marks that user's last item, not the
  history's last item.
- The history keeps, per user, a list of their steps (the revisions of the
  items in each) and a redo list.
- Because a step is made of one user's own items, a vim insert stays one step
  even when others' edits fall in between. The vim engine already calls
  `markMajor` once at the end of an insert (`vimengine.cpp`).

### Undoing a step

`undoMajor(user)` takes the user's last step `S`:

1. **When `S` is the end of the history**, meaning no item by anyone else
   comes after its first item, undo works exactly as today: the items are
   reverted and removed, and go to the user's redo list. This is always the
   case for one user, so working alone does not change.
2. **Otherwise** the step is undone with new edits:
   - For each item of `S`, newest first, `revert(item.edit)` is moved through
     every later item in the history (`movePosition`, as for cursors).
   - **Check:** at the moved position, the buffer must still contain exactly
     the text the item inserted. If someone has changed any part of it since,
     the whole undo is refused with "Can't undo: Anna changed this text
     since". Nothing is applied.
   - If every item passes, the inverses are applied as **one new step by
     you**, with the kind `Undo`. Others' later edits stay, and your text
     comes back.
   - The new step goes on your redo list as a reference to what was undone,
     so redo uses the same procedure the other way.

### Redo, and other details

- **Redo** follows the same two cases. Your redo list is cleared when you
  make a new edit, and only by your edits.
- **Markers** (Load, Save) are passed over as today.
- **Format on save** (decided): the formatter's edits are part of the step of
  the user who saved.
- **What doesn't change:** a single user's history, `undo()`, `redo()` and
  every existing history test stay the same. Undo per user is added next to
  them.
- **Cost:** checking case 1 is a comparison of revisions. Case 2 moves a
  position through the edits after the step. That is linear in how many edits
  others made since, which is small for any undo a person would want.

## What is shared and what is yours

| Yours | Shared |
|---|---|
| Windows, splits, open editors, scroll | Buffers and their text |
| Mode, keymap (vim or human), `.` repeat | Files, saving, autosave, reload from disk |
| Registers and your clipboard | The project, file tree contents, git status |
| Search, find in project results, jump list | Project settings (`.medit.json`) |
| Undo and redo | Console output, build and run |
| Theme and font size (the client's) | The debugger session |

Some commands affect others, so they behave like this:

- **Closing a buffer** closes it in your windows. The buffer stays loaded
  while anyone else has it open. Unsaved changes are only asked about when you
  are the last person with that buffer.
- **Quitting** closes your session (see below), not everyone's.
- **Saving** saves for everyone, as the buffer is shared. The save, and the
  formatter's edits, move others' cursors like any other edit.
- **Changing a project setting** changes it for everyone, as it is the file.
  A per-user setting, such as the keymap or the theme, is a session override
  and is not written to the user's settings file on the server.
- **Console, build and debugger:** they are shared, and output goes to
  everyone's console. A build started while one is running is refused with
  "Anna is building".

## When the session ends

- `quit` in a server ends **your** session. The server keeps running while
  anyone is connected.
- **The last person leaves** with `quit`: it behaves as quitting medit today
  (unsaved changes are asked about), then the server stops.
- **The last connection drops** without `quit` (a closed browser tab, a
  network failure): the server waits for a reconnect for a while
  (`--linger`, default 5 minutes). Autosave has saved the changes in the
  meantime. Then it stops.
- **In a container** that should keep running, use `--keep-running`. The
  server then stops only on a signal.
- **The server's own screen:** when medit was started normally and then began
  sharing, the local user is a user like the others. Quitting there also only
  ends that session while others are connected. A `stop_sharing` command
  disconnects everyone else.

## Opening a session to the internet

By default the server listens on 127.0.0.1 with a token in the address (see
the web server design). To let someone in from the internet for a while:

```sh
medit --host web --addr 0.0.0.0 --password-file pass.txt --open-for 2h
```

- **The password:** when no file is given, medit makes one and prints it once:
  six random words (about 77 bits) or 24 random characters. Passwords shorter
  than 16 characters are refused.
- **Logging in:** the page asks for the password and posts it once. The
  server answers with a session cookie (`HttpOnly`, `SameSite=Strict`, and
  `Secure` behind TLS), and the WebSocket upgrade checks the cookie. The
  comparison takes constant time.
- **Guessing:** after 5 wrong passwords from one address within a minute,
  that address waits a minute. Every failure is logged.
- **`--open-for`:** after that time no new logins are accepted. People who
  are already in stay.
- **TLS:** a password over plain HTTP on the internet can be read on the way.
  The docs give a container recipe, medit behind Caddy with automatic HTTPS.
  medit warns at start when it listens on more than localhost without being
  told it is behind TLS.
- **A container as a sandbox:** anyone who is in can run the console and
  build commands. Running the shared session in a container limits what they
  can reach to the project in the container. The docs recommend it for any
  session open to the internet.

Later, roles could narrow this: someone who may only read, or who may edit
but not run commands. The `Users` registry is where a role would be kept.

## Steps

Each step is testable on its own. The tests use two `MainWindow`s on one
`CoreEnvironment`, as the test of another editor's cursor already does.

| Step | What | Test |
|---|---|---|
| 1 | Quitting ends one session; the server stops when the last user leaves; `--linger`, `--keep-running` | Two users; the first quits and the second still works; the server stops after the second |
| 2 | `Users` registry, names in hello, join and leave notices | Join and leave appear in the other user's status line |
| 3 | Colours; others' cursors and selections in `BufferView` | A mock screen shows Bo's cursor style at Bo's position in Anna's view |
| 4 | `users` list, `goto_user`, status line marks | Going to a user opens their buffer at their cursor |
| 5 | `follow` | Anna follows Bo; Bo moves to another file; Anna's editor shows it; a key stops following |
| 6 | `author` on history items, `markMajor(user)`, steps per user (case 1 only) | All existing history tests unchanged; per-user steps are recorded |
| 7 | Undo by new edits (case 2), with the conflict check and redo | Interleaved edits; undo keeps the other's text; a conflict is refused and nothing changes |
| 8 | Closing a buffer and saving with others present; a build is refused while one runs | Closing does not unload a buffer another user has open |
| 9 | Password login, `--open-for`, rate limit, container recipe in the docs | Wrong password, too many tries, an expired opening |

Steps 1–5 only need the web server's stage 1. Steps 6–7 can be done at any
time, since they only touch `History` and are tested without a network.

## Open questions

- Should the server's own screen be allowed to start sharing (`share`
  command), or is sharing always started with `--host`? The design allows
  both; `--host` comes first.
- When Bo follows Anna and Anna opens a popup (palette, find), should Bo see
  it? This design says no: only the buffer and position.
- Names shown in the text (`◂ Anna`): always, or only for a few seconds after
  the person moves?
