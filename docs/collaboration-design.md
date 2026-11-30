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

### The lounge

Everyone who connects to a shared session lands in the same buffer: the
lounge, a buffer that lives in memory for the session and is never written
to disk (`MemoryFile`). People meet there, see each other's cursors, and can
write notes to each other. A file the server was started with is opened too,
behind it (back, or Ctrl+Tab). The host who starts sharing stays where they
are; `lounge` in the palette goes there.

### Cursors and selections in the text

Done: `CoreEnvironment` keeps each window's presence (`core/presence.h`):
its user, name, and a function for its current buffer, cursor and
selection. Before drawing, a window gives each editor the others' cursors in
its buffer (`Editor::otherCursors`), and the editor draws them under its own
selection. When a user's events have been handled, the others draw again.
The palette has six user colours (`user-1` to `user-6`, with
`-selection`). A guest's name is what they gave when asking to come in;
otherwise "user N".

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

Done (steps 6 and 7): `History::AuthorScope` in `main.cpp` makes the
current user the author of every edit made while their keys are handled.
An edit nobody typed (a reload) at the end of the history is undone first,
by anyone, so a reload can still be taken back. The redo list for undoes
done the ordinary way is still shared, and cleared by anyone's edit.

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
| Mode, keymap (vim or human, see below), `.` repeat | Files, saving, autosave, reload from disk |
| Registers and your clipboard | The project, file tree contents, git status |
| Search, find in project results, jump list | Project settings (`.medit.json`) |
| Undo and redo | Console output, build and run |
| Theme and font size (the client's) | The debugger session |

**Vim or human mode is each person's own.** Some people who connect will not
want vim, so the client says which it wants in its hello. The browser keeps
the choice in `localStorage`. Today `switch_vim_mode` writes the keymap to the
global settings file (`keepGlobalSetting`), and every window applies it. In a
shared session that would switch everyone, and change the host's saved
choice. For anyone but the server's own screen, the switch must become a
session override (`keymapOverride`) that is sent back to the client to
remember. The first time someone joins without a saved choice, the welcome
asks "vim or not?".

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
- **Keeping it open:** a setting, `keep_server_open`, lets the server stay
  up after everyone has left, as `--keep-running` does.
- **The server's own screen:** when medit was started normally and then began
  sharing, the local user is a user like the others. Quitting there also only
  ends that session while others are connected. A `stop_sharing` command
  disconnects everyone else.

## Sharing from inside medit

The command `share` starts the server in the running medit:

- The person at the screen becomes the first user.
- The address to give others is shown and copied to the clipboard.
- `stop_sharing` disconnects everyone else and stops listening.

`MainData` already keeps a list of users. The server only has to be startable
after the program has started, not only with `--host`.

**Serving through your own server (the first way).** The settings say how to
reach it, and `share` (a button in the status line too) does the rest:

| Setting | Example |
|---|---|
| `share_ssh_host` | `you@server` (your SSH config and agent are used) |
| `share_remote_socket` | `/run/medit/you.sock` (what nginx passes on to) |
| `share_url` | `https://server/medit/` (shown and copied when sharing starts) |

These are global settings, not project settings. They describe your server,
not the project, and must not travel with a shared `.medit.json`.

When you press share, medit:
1. Serves its WebSocket on a Unix socket of its own, under
   `$XDG_RUNTIME_DIR/medit/`, readable only by you.
2. Starts `ssh -N -o ExitOnForwardFailure=yes -o ServerAliveInterval=30
   -R <share_remote_socket>:<own socket> <share_ssh_host>`. It runs through the
   command runner, without a shell.
3. Shows "sharing at https://server/medit/" and copies the address.
4. Shows when someone joins, for you to approve.

When ssh exits (a failed login, a lost network), sharing stops and the status
line says why. ssh's own messages go to the console. `stop_sharing` stops ssh
and disconnects the guests. On the server, all that is needed is nginx's
password (`auth_basic`) and the `proxy_pass` to the socket.

Later, the same button could instead register the session with a server that
runs all the time (the hub below), without SSH.

**How `share` is built.**

- **The control:** `ISharing` in `CoreEnvironment` is an interface that
  `main.cpp` implements, as it owns the users and the server. The commands
  `share` and `stop_sharing` call it.
- **The settings** (global):

  | Setting | What |
  |---|---|
  | `share_ssh_host` | `you@server`; empty: no tunnel, listen on localhost:`share_port` (for trying it on one machine) |
  | `share_remote_socket` | The socket on the server that nginx passes on to |
  | `share_url` | The address to give others; the token is added |
  | `share_port` | Without a tunnel: the port (4304) |
  | `share_approval` | Who lets a new person in: `host` (who started sharing, the default), `anyone` (any user already in), or `none` |
  | `web_root` | The browser client's files (`build/emscripten/client`) |

- **Starting:** `share` makes a new token and serves the WebSocket on
  `$XDG_RUNTIME_DIR/medit/share-<pid>.sock` (mode 0600). With a host it also
  starts `ssh -N -o ExitOnForwardFailure=yes -o ServerAliveInterval=30 -R
  <remote>:<local> <host>` through the command runner. The address with the
  token is shown in the status line and copied to the clipboard.
- **Stopping:** when ssh exits, sharing stops. Its exit code is in the status
  line, and its output on the `server` channel.
- **Waiting to be let in:** a new connection gets a screen of its own at
  once, saying "waiting for Anna to let you in". The approver gets a popup:
  "someone wants to join: let in / turn away". Letting in makes a user of
  the same screen (the same `SerializeScreen`, which has had the hello).
  Turning away closes the connection.
- **`stop_sharing`** stops ssh and the server, and disconnects every user
  that came through it.
- **Asking to come in with a name and a message** (done): the server asks a
  waiting guest "who" (`SerializeScreen::askWho`), and the host is asked only
  once the guest answers ("introduce"). The browser page asks for a name and
  a short message ("Anna: here for the review"); a thin client without a
  form answers with the system's user name. It remembers the name in
  `localStorage`, and the message is shown in the host's question. Both are
  limited in length and shown as plain text. They are sent in the answer, `introduce`. The name is also the user's name in the session
  (see Users).
- **Files outside the project:** a guest's window may only open files under
  the project's root (after resolving `..` and links), unless the host's
  setting `share_outside_project` is on; it is off by default. This applies
  to the guest's open, file tree, find in project, the console's file
  locations and save as. The host's own window is not limited. It is not a
  sandbox, since the console and builds can still run anything (see "A
  container as a sandbox"), but it stops the easy mistakes and the casual
  look around.
  - **Done, as a first layer:** the checks are where a guest's window acts
    (`MainWindow::mayUse`): open, save as, `rename_file` and `remove_file`.
    `restart_medit` and `recent_projects` are refused for guests whatever
    the setting, as they would restart medit for everyone.
  - **The hard limit (done):** a restricted `IFileSystem`, a decorator
    around the real one that refuses every path outside its roots (after
    `..` and links). Each guest's window gets one, and what the guest does
    (open, save, rename, remove, the file tree, find in project) goes
    through it, so a path that a check above forgets is still refused. The
    shared buffers stay with the core: the limit is on what a guest asks to
    open or write. A buffer the host has open outside the project is not
    given to a guest either.
    - Built as `RestrictedFileSystem` (`src/files`). The core keeps one for
      each set of roots for as long as it lives, as a buffer opened through
      it keeps it for saving. `MainWindow::fileSystem()` (and
      `IEnvironment::fileSystem()`) gives a window its own. `Files::open`,
      `save`, `rename` and `remove` take it.
    - Without sharing, and for the host, nothing is limited.
  - **More folders:** `share_allowed_paths`, folders that guests may also
    reach (a shared library next to the project, say), separated by `:` as
    in PATH; `~` is the home directory, and a relative one is from the
    project's root.
  - **The host's settings are the host's.** A guest could otherwise change
    them in three ways, each closed:
    1. The settings that decide what guests may do (the Sharing section)
       are `hostOnly`: read from the global settings only, never from a
       project's `.medit.json`, which guests can edit; the project's form
       does not show them.
    2. A guest's settings form shows the global settings read-only.
    3. A guest's file system refuses medit's own settings directory
       (`~/.config/medit`) even inside an allowed folder, say when the
       shared project is the home directory.
- **The host quitting** (medit started normally, then shared) ends sharing
  and medit, instead of leaving medit running unseen in their terminal.
- **Done:** `share`, `stop_sharing`, the settings, waiting to be let in, and
  ssh's errors in the host's status line. Tried with a browser on one machine;
  the tunnel to a real server is not tried yet (there was no ssh where it was
  written).

**Asking before letting someone in.** Whatever the way in, a new person is
first shown to those already in the session: "Anna wants to join — allow /
deny". Only then do they get a screen. A leaked link or password alone is then
not enough. `--auto-admit` turns this off, for a session someone runs
unattended in a container.

## Ways in

The safest way is the one that needs the least new security code in medit.
Every way in gives what a medit session gives, which includes the console and
build commands: a shell as the server's user. So the questions are who gets
in, and what the session can reach (a container limits that).

### SSH, for people with a key

SSH is mature and audited, and many people already have keys. Two ways to
use it:

1. **A forced command.** The guest's key in `authorized_keys` may only start
   the thin client in the terminal, connected to the running session over a
   Unix socket:

   ```
   restrict,pty,command="medit --connect unix --cli" ssh-ed25519 AAAA… anna
   ```

   Anna runs `ssh -t you@host` and gets medit in her terminal. There is no
   shell, and no port forwarding. Running it as a separate Unix user is better
   still, so that only the socket is shared.
2. **A tunnel to the browser.** The key may only forward to medit's port:

   ```
   restrict,port-forwarding,permitopen="127.0.0.1:8080",command="/bin/false" ssh-ed25519 AAAA… anna
   ```

   Anna runs `ssh -N -L 8080:127.0.0.1:8080 you@host` and opens
   `http://localhost:8080`. medit is never reachable from the internet.

Both need a Unix socket transport (`--host unix`, `--connect unix`). It is
also the right transport on one machine, as it has file permissions.

### A private network

With WireGuard or Tailscale, medit listens only on the private network's
address. Tailscale can share one machine with one person. This needs nothing
in medit apart from `--addr`.

### Behind your own nginx

With TLS already set up in nginx, medit listens on 127.0.0.1 and nginx passes
a path on to it:

```nginx
location /medit/ {
    proxy_pass http://127.0.0.1:8080/;
    proxy_http_version 1.1;
    proxy_set_header Upgrade $http_upgrade;
    proxy_set_header Connection "upgrade";
    proxy_read_timeout 1h;
}
```

A complete example, with the tunnel, the socket's directory and the
password: `docs/examples/nginx-medit.conf`.

medit's page must then use relative addresses, so that it works under
`/medit/`. nginx's `auth_basic` can add a second password in front. Together
with `--open-for` and asking before letting someone in, this is the first way
to open a session to the internet.

### medit at home, nginx on a server

When medit runs on a laptop behind NAT and nginx runs on a server, the laptop
connects out with a reverse tunnel. The server's port 8080 then leads to
medit:

```sh
ssh -N -R 8080:127.0.0.1:8080 you@server
```

The nginx setup above then works unchanged. It is a relay that is your own
server: nginx sees the session in plain text, which is fine because you trust
it. With `auth_basic`, the browser sends the password with every request to
that path, the WebSocket upgrade included. So nginx guards the upgrade itself,
and medit needs no cookie there. The cookie login is for when medit is
reached without nginx.

**Sockets, not ports.** A port is a number that any program can take.
- When the tunnel is down and another program on the server listens on 8080,
  nginx sends the internet to that program.
- When medit is not running at home and another program listens there on
  8080, the tunnel leads to that one.

Unix sockets close both: they are files, with an owner and permissions, and
only medit creates its own. OpenSSH forwards socket to socket:

```sh
ssh -N -R /run/medit/you.sock:/run/user/1000/medit/web.sock you@server
```

```nginx
proxy_pass http://unix:/run/medit/you.sock:/;
```

This needs three things:
- **medit:** it serves its WebSocket on a Unix socket as well
  (`--host web --socket PATH`).
- **sshd:** `StreamLocalBindUnlink yes`, so that a socket left from an
  earlier tunnel is replaced, and `StreamLocalBindMask 0117`, so that the
  socket is the group's (nginx's) too; by default it is the owner's only.
- **The directory:** `/run/medit` is shared with nginx's group, and nobody
  else can write in it.

Keep sshd's `GatewayPorts no` (the default) in any case. A forwarded port
then only listens on the server's loopback and is never reachable around
nginx.

Without SSH, medit itself could connect out to the server as the host of a
session. The order is then:
1. **The host signs in first.** medit connects out and proves it is the
   host, with a host key that only the server knows and that is kept apart
   from the guests' password. Without this, anyone could register as "your"
   medit and catch your guests' keys.
2. **The session opens.** Only while a signed-in host is connected does the
   server let guests in, on that session's path.
3. **Guests sign in to the server** (`auth_basic` or the token in the link).
4. **The host approves each guest** before they get a screen.

With `ssh -R`, step 1 is the SSH key: only you can open the tunnel.

### One endpoint for every client

The WebSocket endpoint serves every kind of client:
- the page from the link, in a browser;
- a native thin client, GUI or terminal, with
  `medit --connect wss://server/medit/`.

Beast can be a WebSocket client too, and does TLS with OpenSSL. The native
client sends the same password (`Authorization` header) or token. The TCP
protocol can then be retired. The Unix socket stays, for the same machine and
for SSH's forced command.

### A relay: share a link

Later, a small relay server could give a link to send to someone, as tmate and
VS Code Live Share do:

- medit connects *out* to the relay, so no port is opened at home and it works
  behind NAT. The relay gives a link with a long random id. The guest's client
  connects to the relay, which only passes the bytes on.
- **End-to-end encryption:** the link carries a key after the `#`
  (`https://relay/s/ab12…#key`). Browsers never send that part to the server.
  medit and the guest's client encrypt with that key, so the relay can't read
  or change anything; it only sees that two parties talk.
- **The link alone is not enough:** asking before letting someone in still
  applies. Links expire (`--open-for`), and `stop_sharing` ends them.

This is safer than forwarding a port. No port is open at home, the relay is
not trusted with the content, and a leaked link still needs approval.
What remains to trust is the page that runs the client. It should come from a
place you control, such as medit's own GitHub Pages, not from the relay.

## Opening a session to the internet with a password

By default the server listens on 127.0.0.1 with a token in the address (see
the web server design). To let someone in from the internet for a while
without SSH or a relay:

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
| 9 | Vim or human mode per person, not written to the global settings | One user switches; the other keeps their mode; the settings file is unchanged |
| 10 | WebSocket on a Unix socket; `share` and `stop_sharing` start and stop the ssh tunnel; the settings; ask before letting someone in | A new connection waits until a user allows it; a fake `ssh` that exits stops sharing with a message |
| 11 | The nginx and sshd recipes in the docs; the thin client over a Unix socket | `--connect unix --cli` in tmux; a real tunnel to a test server |
| 12 | Password login, `--open-for`, rate limit, nginx and container recipes in the docs | Wrong password, too many tries, an expired opening |
| 13 | A name and a message when asking to come in | The host's question shows them; a long or odd one is cut and shown as text |
| 14 | Guests limited to the project's files (`share_outside_project`, off) | A guest's open of `../x` or an absolute path outside is refused; the host's is not |
| later | Relay with links and end-to-end encryption; builds per worktree; one medit per machine | |

Steps 1–5 only need the web server's stage 1. Steps 6–7 can be done at any
time, since they only touch `History` and are tested without a network.

### A hub with hole punching

A hub can do more than pass bytes on: it can introduce the two sides so that
they connect directly, through both NATs (hole punching). Browsers already do
this with WebRTC:
- **ICE** finds a way through: STUN for the public address, and a TURN relay
  when no direct way works.
- **Data channels** carry the messages, encrypted with DTLS.

On medit's side, libdatachannel (C++) speaks the same protocol. The hub is
then only the signalling server: it passes the two sides' offers (SDP)
between them and never sees the session.

**The hub must not be able to step in between.** A hub that passes the offers
could swap the DTLS fingerprints in them and sit in the middle. Two
protections close that:
- the offers are signed with the key from the link's `#`, which the hub never
  sees;
- both screens show a short code to compare, as when pairing Bluetooth.

**Encryption:** for this, and for the relay above, use an existing protocol,
such as Noise with the link's key as a pre-shared key. It gives encryption,
proof that both sides have the key, and forward secrecy. Don't build a
protocol of our own.

**What a hub can still do:**
- It sees who talks to whom, and their IP addresses.
- It can refuse service.
- If it also serves the client page, it can serve a bad one. The page must
  come from elsewhere.

It cannot read or change the session, or get in without approval.

**Which first:** an editor sends little, about 200 bytes per key. The relay's
bandwidth doesn't matter, only its latency, and a relay close to both is
enough. So a relay with end-to-end encryption comes first: it is simpler and
always works. Hole punching is an optimisation that can come later; the relay
is then its fallback (in the role of TURN). Until then, Tailscale already
does exactly this: hole punching, WireGuard, and relays when hole punching
fails.

## Later: one medit per machine

In the long run, one medit could run per machine, and every window would be a
thin client to it, as with Emacs' daemon or Neovim's server. Opening a file
would then be fast, buffers would be shared between windows, and sharing
would only mean letting another person's client in.

The design above already allows it: the local window would be a thin client
over the Unix socket. The cost is that one crash takes every window with it.
It is not a step yet.

## Open problems

**Builds, consoles and worktrees.** Sharing one console is right when two
people work on the same checkout. With two worktrees, each wants to build in
their own at the same time. One direction:

- A build or a console belongs to a worktree (the project root of the file it
  was started from), not to the session.
- People in the same worktree share it, and see the same output.
- People in different worktrees get their own, and both can run at once.
- Your console shows the one for the worktree of your current file.

This is connected to the todo item about separate views for worktrees, and is
left to work out later.

## Open questions

- When Bo follows Anna and Anna opens a popup (palette, find), should Bo see
  it? This design says no: only the buffer and position.
- Names shown in the text (`◂ Anna`): always, or only for a few seconds after
  the person moves?
