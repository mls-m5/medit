# Design: medit's version, and refusing what doesn't match

Status: proposed.

## Goals

1. Every medit knows its version: `medit --version`, the help, and the log
   when a server starts.
2. A client and a server that can't talk to each other say so, and stop,
   instead of failing in odd ways.
3. Two builds that can talk to each other are not refused only because they
   differ a little.

## The version

The form is `major.minor.step+githash[-dirty]`, for example
`0.4.2+a1b2c3d-dirty`:

| Part | Raised when | Example |
|---|---|---|
| `major` | A large change; it starts `minor` and `step` over | `0` → `1` |
| `minor` | A **breaking** change: messages that an older build would misread, or a removed message | `0.4` → `0.5` |
| `step` | Anything else that is released: fixes, new messages that an older build may ignore | `0.4.2` → `0.4.3` |
| `githash` | Every commit; set by the build | `a1b2c3d` |
| `-dirty` | The build had uncommitted changes | |

- `major`, `minor` and `step` are written in the root `CMakeLists.txt`
  (`project(medit VERSION 0.4.2)`). They are raised by hand in the commit that
  makes the change.
- The hash and `-dirty` come from `git describe --always --dirty`, run at
  build time, not only when CMake configures. Without that, an older hash
  would stay in a build directory. A small CMake script writes
  `generated/version.cpp` only when its text changes, so that an unchanged
  version does not rebuild anything.
- Without git (a source archive) the hash is `unknown`.
- The emscripten build gets the same file. The page shows the version in its
  caption.

```cpp
struct Version {
    int major, minor, step;
    std::string git; // "a1b2c3d" or "a1b2c3d-dirty"
    std::string text() const; // "0.4.2+a1b2c3d-dirty"
};
const Version &meditVersion();
```

## In the protocol

**The numbers are sent, and the hash is only shown.** The server's first
message, and the client's first, carry the version:

```json
{"method": "hello", "version": [0, 4, 2], "build": "a1b2c3d-dirty"}
```

- **The rule:** the same `major` and `minor` can talk. A different `step` is
  fine, since a step only adds what the other side may ignore. Each side
  ignores a message or a field it doesn't know.
- **On a mismatch:**
  - the client draws on its screen "the server is medit 0.5.1, this is
    0.4.2: use the same 0.x on both" and stops;
  - the server logs it and closes the connection.
- **The hash** is never compared. It is logged on both sides when a client
  connects, which helps when looking for a bug between two builds. A server
  that is `-dirty` is logged as such.
- The version is in the hello only, not in every message. A connection can't
  change version halfway, so once checked it stays right, and every frame
  stays smaller. The hello is checked before anything else is handled.

The `protocolVersion = 1` that `SerializeScreen` sends now (not yet
committed) becomes this. Until a hello has been answered, the client handles
nothing but the hello.

## Steps

| Step | What | Test |
|---|---|---|
| 1 | `project(VERSION)`, the generated `version.cpp`, `meditVersion()`, `--version` | `--version` prints the form; a dirty tree gives `-dirty` |
| 2 | Hello both ways with the numbers and the build; the compatibility rule | A client with another minor is refused with the message; another step is accepted |
| 3 | The version in the help, the server's log, and the web page's caption | |

## Open questions

- Which version to start at: `0.1.0`, or the year (`2026.1.0`)?
- Should the browser client, which the server serves itself, also be
  checked? It always comes from the same build, unless the browser cached an
  older page. The hello catches that too, so the proposal is yes, the same
  way.
