# Vim in medit: review and plan

Status: being implemented. Done: the parser (`src/modes/vim/vimparser`),
the engine (`vimengine`), normal, insert and visual mode on them
(`vimmodes`), the vim state per editor. Of the 1483 generated cases, 4
differ now (677 before). `"keymap": "human"` (or `switch_vim_mode`,
`--keymap human`) gives human mode instead: typing types, one undo step per
word (`src/modes/humanmode`). Not yet: step 0's modes made once per editor (the
state already is per editor), the clipboard setting, Ctrl+Q
blocks, `d/foo<cr>` (an operator with a search), macros, `=`, the command
line.

## How it worked before the rewrite

The old code below was removed once the engine had all of it (normal and
visual mode in `src/modes/vim`, the old `vimcommands.cpp` and the commands
only it used).

| Part | Where | What it does |
|---|---|---|
| Modes | `src/modes/{normal,insert,visual,parent}mode.cpp`, `mode.{h,cpp}` | A `Mode` has a `KeyMap` (single keys), a `BufferKeyMap` (typed sequences such as `dd`) with a custom match function, a default action, and a parent mode (medit's shortcuts) that is asked first |
| Counts | `Mode::keyPress` | Digits before a command build `repetitions()` |
| Grammar | `findVimAction`, `getMotion`, `getSelectionFunction` in `src/script/vimcommands.cpp` | Recognizes `r<c>`, a motion, or `c`/`d`/`y` + a motion or `i`/`a` + an object |
| Motions | the `map` in `vimcommands.cpp`, plus `f`/`t`/`F` | `h j k l w b e 0 $ ^ g_ gg G %`; each is a cursor → cursor function |
| Commands | `StandardCommands` (`dd`, `yy`, `p`, `o`, `J`, `x`, `u`, ...) | Separate functions, some bound in `KeyMap`, some in the `BufferKeyMap` |
| Undo | `History`, `Mode::isEverythingMajor` | Every key in normal mode is a major step; insert mode is not |
| Registers | `core/registers.h` | One register with text and an `isLine` flag |
| Tests | `test/res/vim_*.md`, generated `test/res/vimgen/` | Cases run through real vim; `known_differences.txt` lists where medit differs |

## How far from vim

Of about 1 480 cases generated with vim 9.0, **677 differ** (46 %):

| Area | Differ |
|---|---|
| motion | 94 of 271 |
| edit (operators, `x`, `p`, `u`, `.`) | 304 of 532 |
| insert | 24 of 136 |
| visual | 113 of 298 |
| combination (two commands) | 142 of 251 |

In 444 cases the cursor is wrong, in 271 the text, in 63 the mode;
9 throw an exception (a command needs the main window in the tests).

Commands that differ in **every** case: `>>`, `cc`, `ci"`, `d%`, `dT`,
`dd.`, `ddP`, `dgg`, `yyP`, `2iX`, `iX<esc>j.`, the motions `+`, `T`, `ge`,
`}`, and in visual mode `v$`, `vj>`, `vwU`, `vwu`, `vw~`, `vwX`. Most of
`dd`, `dG`, `dj`, `dk`, `de`, `d0`, `J`, `W`/`B`/`E`, `{`, `%` differ too.

## Why: the root causes

1. **Motions have no type.** In vim a motion is *exclusive* (`w`, `b`, `0`),
   *inclusive* (`e`, `$`, `f`, `%`) or *linewise* (`j`, `k`, `G`, `gg`, `+`,
   `-`). An operator uses that: `dj` deletes two whole lines, `de` includes
   the last character, `dG` deletes to the end of the file by lines. medit
   treats every motion as a character range from the cursor, so `dj`, `dk`,
   `dG`, `dgg`, `de`, `d%`, `d0` all come out wrong.
2. **No grammar, but special cases.** Vim's normal mode is one grammar:
   `["x][count] operator [count] (motion | text object)`, or `[count]
   command`. medit has three overlapping mechanisms (`KeyMap`,
   `BufferKeyMap` entries, a custom match function) and special entries:
   `dd`, `dw` ("does not use normal w-motion"), `yw`, `cc` twice (the second
   is never used), `>`/`<` as single keys instead of `>>`/`<<` and `>{motion}`.
   Counts after the operator (`d2w`) and multiplied counts (`2d3w`) are not
   parsed.
3. **Registers are not linewise.** A line yanked with `yy` must be put on
   its own line by `p`/`P`, below or above; `ddP`, `yyP`, `ddp` and `djyyp`
   differ because the line kind is not kept through every path. There are no
   named registers (`"a`), no numbered ones (`"0`, `"1`), no `"_`.
4. **`.` (repeat) does not exist.** Every `x.`, `dd.`, `dw.`, `iX<esc>j.`
   differs.
5. **Undo steps are keys, not commands.** In vim a command is one undo step,
   and an insert (from `i` to `<esc>`, also `cw...<esc>`) is one more; `u`
   after `ciwX<esc>`, `dd`, `x`, `dw` differs here.
6. **The cursor after commands.** Where vim leaves the cursor after `dd`,
   `p`, `P`, `u`, `J`, `>>` follows rules (first non-blank, start of the
   put text, ...) that are not implemented; this is most of the 444 cursor
   differences.
7. **Missing commands.** Motions `+ - ge W B E { } T ; , H M L * # n N / ?`;
   text objects `aw` (with its spaces), `ap`, `ip`, `it`, `at`; operators
   `>` `<` `=` `g~` `gu` `gU` with motions; visual `U u ~ X > < J`;
   `2iX<esc>` (counts for inserts); `gv`; marks (`m`, `'`, `` ` ``); macros
   (`q`, `@`); the command line (`:w`, `:q`, `:s`, `:<line>`).

## Proposal: a vim command parser and a small vim "engine"

Replace the vim parts of the normal and visual modes (not insert mode,
which works well, nor medit's own shortcuts) with:

```text
 keys ──► VimParser ──► VimCommand ──► VimEngine ──► Editor / Buffer / Registers
          (state machine:   {register, count, operator,
           NeedMore/Done/    motion | object | command,
           Invalid)          count2, char argument}
```

- **`VimParser`**: an incremental parser of vim's grammar. It takes one key
  and says *need more*, *done* (with a `VimCommand`) or *invalid* (the keys
  are dropped, as vim beeps). It replaces `BufferKeyMap`, the custom match
  functions and the special entries; `Mode` keeps the parent mode (medit's
  shortcuts) and insert mode as they are.
- **Tables** instead of code per command:
  - motions with their type (exclusive, inclusive, linewise) and flags (a
    jump, for `''`; keeps the wanted column);
  - text objects (`iw aw iW aW is as ip ap i( a( i" a" it at`, ...);
  - operators (`d c y > < = g~ gu gU gq`); a doubled operator (`dd`, `>>`,
    `gUU`) is the operator on `count` lines;
  - commands (`x X p P J u <C-r> . ~ r i a o O I A s S C D Y`, ...).
- **`VimEngine`** runs a command: a motion moves the cursor; an operator
  gets a range from the motion's type and acts on it. For a linewise range
  it acts on whole lines, the register gets a linewise value, and the cursor
  follows vim's rules for each operator.
- **Registers**: charwise, linewise, blockwise values; the unnamed
  register, `"0` (yank), `"1`-`"9` (deletes of lines), `"a`-`"z` (and
  `"A` to append), `"_`, and `"+` for the system clipboard (medit's
  clipboard).
- **Repeat**: the last change is kept as its keys, also the text typed in
  the insert it started (`cwfoo<esc>`); `.` runs them again through the
  parser, with a new count if one is given. One mechanism for every change.
- **Undo**: one step for each change command, the insert it starts
  included; the engine marks the step when a command ends, not each key.
- **Search**: `/`, `?`, `n`, `N`, `*`, `#` on the find bar's engine
  (`Searcher`). `/` and `?` open the find bar with its options (Alt+C, W,
  R) and history (Alt+Up); the cursor follows the match as it is typed,
  Enter keeps it there, Escape puts it back. `n` and `N` go on with the
  same query and options, and replace (Ctrl+H) starts with it. In visual
  mode the selection follows. Later: as motions, so that `d/foo<cr>` works
  too.
- **Command line** (later): `:` with `:w`, `:q`, `:wq`, `:e`, `:<line>`,
  `:s/a/b/g` (also with `%`), on medit's commands.

The parser and the engine work on `Editor`/`Buffer` and the registers only,
so the tests run them without a main window (this removes the 9 exceptions).

## Plan

0. **Modes that live**: modes made once per editor, key bindings built
   once, the vim state per editor; `keymap` and the clipboard setting.

Each step is measured by the generated tests: `known_differences.txt` is
written again after each step and should shrink; no case that passes may
start to differ. New cases (search, registers, marks, `.`) are added to the
generator, since vim 9.0 is available to run it.

1. **Motion types and linewise operators**: the type in the motion table,
   ranges from it, linewise delete/yank/change, the cursor after them.
   Expected to fix most of `dj dk dG dgg de d0 d% dd`.
2. **Linewise registers and put**: `p`/`P` of lines, the cursor after a put,
   `"0`-`"9`, named registers, `"_`.
3. **The parser**: the grammar with counts before and after the operator,
   doubled operators, `>`/`<`/`g~`/`gu`/`gU` with motions; the special
   entries go. The `BufferKeyMap` stays for medit's own sequences if any.
4. **Undo steps and `.`**: one step per change; repeat from the recorded
   keys.
5. **Missing motions and objects**: `+ - ge W B E { } T ; , H M L % aw ap`.
6. **Visual mode on the engine**: `v`, `V` (linewise), `Ctrl+V` (block)
   ranges for every operator; `o`, `gv`, `U u ~ J > <`.
7. **Search motions**: `/ ? n N * #` on `Searcher`, highlighted like the
   find bar.
8. **Marks and macros**: `m`, `'`, `` ` ``, `q`, `@`, `@@`.
9. **Command line**: `:` with the commands above.

Steps 1–4 are the base; together they should take the differences from 677
to well under half. Each step is one or a few commits with the regenerated
list.

## Known limitations

Cases generated with vim that medit does differently, rare enough to leave
(operator, 2026-11-29); `test/res/vimgen/known_differences.txt` lists them:

- `ciw` on an empty line: vim takes the line break too and joins the line
  with the one above (`dd.ciwX<esc>`).
- `diw` on a line of only one character, then `yiw` and `P` on the empty
  line it leaves (`diwyiwP`).
- Where `u` puts the cursor after some combinations (`2dwciwX<esc>u`,
  `ci(X<esc>ddu`): the text is right.

## Decisions (operator, 2026-11-29)

- **A real parser and engine** for the vim parts of normal and visual mode,
  done properly even if it is laborious.
- **Not everything is rewritten.** `Editor`, `Buffer` and its one history,
  most of `StandardCommands`, `KeyMap`, insert mode and medit's own
  shortcuts (the parent mode) stay. Rewritten: the vim grammar
  (`BufferKeyMap`, the custom match functions, the special entries and
  `findVimAction` go) and how modes live:
  - today a new mode object, with its key maps and functions, is made at
    every mode switch (`createNormalMode()` and the others, from 22
    places);
  - instead each editor keeps its modes, made once, with key bindings that
    are built once (and can be configured), and a **vim state** per editor
    (the half-typed command, counts, the register, the last change for `.`,
    the visual anchor), so that state survives a mode switch; a switch only
    selects the mode.
- **A plain editor without vim**: a setting `keymap`, `"vim"` (the default)
  or `"standard"` (always typing, medit's shortcuts, Shift+arrows select).
- **One history**: Ctrl+Z (smaller steps) and `u` (a whole command) always
  go through the buffer's one history, as does every change of a buffer's
  text; the engine marks where a command ends.
- **Clipboard**: a setting, off by default: vim's registers stay in medit.
  Ctrl+C with a selection (and Ctrl+X) always copies to the clipboard.
- **Ctrl keys**: medit's shortcuts go first (`ctrl_keys`, as today).
  Ctrl+V stays paste; block selection is Ctrl+Q (as vim on Windows; the
  terminal is in raw mode, so it reaches medit). Redo: Ctrl+Shift+Z in the
  GUI; terminals send it as Ctrl+Z, so Ctrl+Y stays redo there too.
- **The command line** (`:`): later.

