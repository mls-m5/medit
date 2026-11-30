# Todo
Todo:
- [x] git tree: `git_log` (and `git_log_file`) shows `git log --graph` in a
      read-only buffer in the editor
- [x] view specific git commits: Enter (or F2) on a commit in the log shows it
generate vim tests from real vim
- [ ] git push ssh with password protected ssh keys
- [ ] Separata vyer för att kunna bygga med flera agenter samtidigt i worktrees. Så att man kan välja vilken 
- [ ] Inbyggd terminal där man kan köra claude code. (stort projekt)
- [ ] När man skriver breakpoints så kommer gdbs felmeddelanden upp på skärmen istället för i terminalen (bug)
- [ ] Scroll thumb för open och palett-vyn

- [x] Show/hide console
- [x] Resize window
- [x] Quick-open
  - [x] A line (and column) after a colon in the locator (Ctrl+O), e.g.
        `main.cpp:120:5`, opens the file there
- [x] Click a file name with a line (and column) in the console's output,
      e.g. `src/main.cpp:120:5: error`, to go there
- [ ] Remove blanks at the end of lines when saving, a setting that can be
      turned off ("trim_whitespace"); on Ctrl+S, not autosave (it would take
      a blank just typed); markdown's two-space line breaks?
- [x] Select by dragging the mouse (GUI, terminal, browser)
- [ ] Vim
  - [x] Rewrite the vim engine (one model for counts, operators and motions
        instead of key maps per mode): src/modes/vim (parser, engine, modes)
  - [x] Generate test cases from real vim: common commands and combinations
        that can behave differently, written in the format of
        test/res/vim_*.md; list where medit differs (docs/vim-tests.md)
  - [x] Fix the commands where medit differs from vim: 677 of 1483 generated
        cases differed, now 4, kept as known limitations (docs/vim-review.md,
        test/res/vimgen/known_differences.txt)
  - [x] Implement a lot of stuff (see docs/vim-review.md for what is left)
  - [x] Multi-letter vim combinations
  - [x] Visual mode
  - [x] Registers
  - [x] Full row visual mode
  - [x] Implement all navigation shortcuts for all modes (iw aw 'i{' etc)
  - [x] r-command (replace single character)
  - [x] Generalized way to handle c, d, y and motion commands
  - [x] / and ? on the find bar; n, N, * and #
  - [ ] ctrl+O ctrl+I to navigate back and fourth (Alt+Left and Alt+Right
        do it now)
- [x] Undo/Redo
  - [x] Improve memory usage for undo/redo
- [x] Multiple open editors
- [x] Keep buffers open in background
- [x] Buffered screen output
- [x] Delayed syntax highlighting
- [x] Save files
- [ ] Find text in file
- [ ] Find text in project
- [ ] Ide-tools
  - [x] Switch headers/source
  - [ ] Find usages
  - [x] Rename symbol
  - [x] Goto definition
  - [x] Auto complete
    - [x] Clang based autocomplete
  - [x] Basic syntax highlighting
    - [x] Clang-based syntax highlighting
- [x] Co-edit files with other people remotely
- [ ] Mouse control
  - [x] Mouse wheel control
  - [x] Move cursor with mouse
  - [ ] Select with mouse drag
- [ ] File synch
  - [x] Detect when open buffer is changed on disk
     - [x] Prompt if buffer contains unsaved changes, otherwise replace
       (done as: reload, merge when far apart, otherwise mark the conflict;
       see docs/file-reload-design.md)
- User interface
  - [x] Save unnamed buffers with popup with ctrl+s
  - [x] Jump to file under cursor (path, markdown links etc) `[[braces syntax]]`
  - [x] Rename current document
  - [x] File view
  - [ ] File name above buffers
  - [ ] Ctrl+tab switch between opened buffers
  - [ ] Layouts that handle splits
  - [x] Resize panels (project tree, console) by dragging their edge with the
        mouse, and with a keyboard shortcut (Ctrl+G, then the arrows)
  - [ ] Projects without .git or .medit.json (e.g. started in the home
        directory): use the start directory as the root without scanning it;
        the tree reads a directory when it is expanded, and a palette command
        makes the directory a project (writes .medit.json)
  - [ ] Use formatting (palette) to handle grouping ({}) or hyperlink marking
  - [ ] Prompt if the user want to save beforeo exits
  - [ ] Prompt to diff pasted data to data in editor (more than per line)
      - [ ] Same logic can be used to view git diffs in editor
  - [ ] Toggle markdown crosses with space
- [ ] ~~Use Lua~~
  - [x] Remove remainders of old scripting engine
  - [ ] ~~Make core functionality callable from lua~~
  - [ ] ~~Implement functions for keybindings in lua~~
  - [ ] ~~Replace mode logic with lua code~~
- [x] ctrl+backspace to erase whole word
- Editors
  - [x] Word wrapping
  - [x] Horizontal scroll
- [ ] Performance improvements for remote connections
   - [ ] Serialize to binary
- [ ] Communication over network sessions
   - [ ] Add interactions for users to add own name
   - [ ] Create some way for users to send short messages to eachother.
   - [ ] Show user cursors on other users screen
- [ ] Git plugin
   - [x] Push
   - [ ] Diff
   - [x] Status
   - [x] Blame
   - [x] Add
   - [x] Commit (interaction where you select which files and write message)
- [x] GDB debugger integration
   - [x] Basic operations, run, set breakpoints step
   - [x] Visualize breakpoints (using annotation system)
- [ ] Console
   - [x] Interact with console (focus, scroll, keypresses etc)
   - [ ] Support for multiple consoles for different usages.
       - [ ] Implement it
       - [ ] Ways to switch between consoles
       - [ ] Open interactions in console as standard (but add option to open in current editor)
   - [ ] Support backspace characters for popen
   - [ ] Make Popenstream support colors in linux
- [ ] Lsp-plugin
    - [ ] Lsp-plugin diagnostics
       - [ ] Command that prints state of lsp-server and also command flags for
             current document
    - [ ] Fix: Lsp urli-s with special characters is not handled properly
    - [ ] Add refactor function (alt+return)
- [ ] Distraction free mode, where you are only allowed to edit the end or the last lines
- [ ] Word wrap (soft)
- [ ] Standard commands that is only available to certain file types
- [ ] Handle problems with separate sources, 
      make it so that each source replace its content when there is something new
      for example lsp-plugin, the compiler or formatter (if it emits error messages)
- [ ] Show error if formatting does not work


## Planned (agreed with the operator, 2026-11-29)

- [x] Annotations: signs left of the line numbers (▶ ● ✖ ▲ ·), the
      debugger's line colored, messages for errors/warnings/notes, the
      cursor line's message in the status line, errors and breakpoints in
      the scrollbar, a click in the sign column toggles a breakpoint,
      show_annotations, F8/Shift+F8, "signs": "ascii", kinds registered by
      source
    - [x] Positions that follow edits (moved with the buffer's edits, until
          their source publishes them again); a breakpoint's sign moves too,
          gdb keeps its line until the next build and run
    - [x] Git changes (+ ~ - since HEAD), search hits
    - [x] Bookmarks (Alt+B, Alt+N, Alt+P; while the file is open)
    - [ ] Coverage, low priority (needs a coverage tool's output:
          gcov/llvm-cov)
- [x] Search, as in docs/search-design.md (approved: keys Ctrl+F, Alt+F,
      F12, F8/Shift+F8; every match shown through annotation kinds; PCRE2
      for regex, a new dependency: docs/build.md, CI, container; case
      handling is my choice)
    - [x] Search engine (PCRE2, optional; std::regex without it)
    - [x] Find bar in the editor's top right corner (popup anchors), every
          match shown (annotation ranges), Alt+C/W/R also in the terminal
    - [x] find_next / find_previous, F8/Shift+F8 after a search
    - [x] Results view (Enter/F2 to open, F8/Shift+F8 next/previous)
    - [x] Find in project (Alt+F; file filter with globs, job thread, open
          buffers' unsaved text, binary and large files skipped)
    - [x] Results stream in as files are searched
    - [x] Results' positions follow edits of open files
    - [x] Find references (F12, LSP textDocument/references; without a
          language server a whole-word find in project); not tried with a
          real clangd yet (none in the sandbox)
    - [x] Replace: Ctrl+H (the palette's replace in the terminal, which
          sends Ctrl+H as Backspace), Enter one, Alt+A all, $1-$9 for regex
          groups; in a results view it replaces the results in their files
    - [x] Search history (Alt+Up/Alt+Down in the bars; for this session)
- [x] Scrolling with the mouse wheel, also in the terminal: 3 lines per
      step in the editor, the tree or the console under the mouse; the
      cursor stays while it is visible (the GUI used PageUp/PageDown)
    - [x] The wheel in popups' lists, "wheel_lines"
    - [ ] Smooth scrolling in the GUI (pixels, not lines), later: the GUI
          draws cells, so this needs a drawing change
- [ ] Multiple cursors (as in VS Code, Sublime, Kakoune), later: add a
      cursor above/below and at the next match of the word or selection
      (Ctrl+D style), every edit and motion at each cursor; needs the
      editor to keep several cursors and selections (TrackedPositions), the
      engine to run a command per cursor in one undo step, and drawing of
      each; think through how it meets vim's visual block (Ctrl+Q)
- [ ] Vim (docs/vim-review.md): done the parser, the engine, normal,
      insert and visual mode (4 of 1483 generated cases differ, known
      limitations), / and ?, human mode ("keymap"), the old normal/visual
      code removed. Left: modes made once per editor, the clipboard
      setting, macros (q, @), =, d/foo<cr> (an operator with a search),
      Ctrl+O/Ctrl+I, Ctrl+Shift+Z redo in the GUI; Ctrl+Q blocks later
      (2026-11-30)
- [x] Flaky: "an unchanged buffer follows its file, also in a subdirectory":
      Timer marked itself running only once its thread got going, so a
      timeout set right after start() was dropped (and a stop() right after
      start() hung); its waits could also miss a notify
- [x] Test framework (mls-unit-test): -j runs each test in a process of
      its own, in parallel, output in order (ctest uses it: 0.9 s instead of
      14 s); --case runs one exact test; -l and --test work again
    - [x] A per-test timeout with -j (--timeout, default 60 s)
    - [x] test/mls-unit-test: 024f643 pushed and recorded
- [x] Run targets: a file's tests first in select_target (listing the
      suites when the list opens is fine now that -l does not run the tests)
- [x] Settings window: long expanded values are cut in the note column; show
      them on the description line
- [x] Opening a diff still runs git on the GUI thread
- [x] End key in tmux arrives as ESC "[4~": Home and End sequences that
      terminfo does not list are defined
- [ ] MainWindow's members are public (a struct): evaluate private or
      public. Outside the class 15 of its 49 members are used, about 185
      times: _env 112 (nearly all the tests' key helper; env() exists),
      _sidebar 17, _layout 13, _commandPalette 12, _inputFocus 6, _editors 6,
      _statusMessage 4, _console 3, and test knobs (_autosaveDelay,
      _switchDelay, _currentEditor). Private would need about ten accessors,
      a focusEditor(i), test setters for the delays, and mechanical test
      changes; it protects invariants such as _currentEditor and _inputFocus
      agreeing. Recommended: a class with those accessors.
- [ ] Indentation per buffer (later): a setting "auto" (or 0), globally or
      in the project, makes each buffer find its own indentation: the first
      indentation in the file, or the step that every indentation divides
      by, so that a file keeps its own style in a code base with several
- [x] Indented wrapped rows: a wrapped row keeps its line's indentation
      (a list item's after its "- "), unless it is over half the width
- [ ] The GUI window that lost its frame (later: the operator has found what
      triggers it)
- [x] toggle_vertical_movement should save to the global settings
- [x] lib/json.h: 8837881 is pushed

## Prioritized changes

- [ ] Faster navigation
   - [ ] Move between opened files in editor (ctrl+tab) show list of opened editors
- [x] Highlighting 

## Writer plugin

- [ ] Simple word frequency analysis

## Feedback
- [ ] Make sure build command works properly, add settings
- [ ] Ways to handle settings
- [x] Add searchable command pallette to make commands runnable (ctrl-p)
- [ ] CMakeLists.txt html and xml-file formatting
- [ ] CMakeLists.txt html and xml-file code highlighting
- [x] Select all (ctrl-a)
- [x] Case insensitive matching in file list and command palette.
- [x] Exit to normal mode when saving.
- [ ] When alt+tab into editor, prevent from typing tab, also when closing other
      windows with ctrl + w
- [ ] Option to restore selection (gv)
- [x] Status line for common operations (for example saving, changing mode)
- [ ] Test: Add margin from the cursor to the bottom of the screen (when not on end of file)
- [ ] Fast way to create matching source for header (interaction with multiple alternative paths)
- [x] Reload file lists when files are added or deleted (using the inotify code)
- [x] Replace selection instead of just inserting when pasting
- [ ] Do something about selection when undoing
- [x] When doing dd in beginning of file nothing happens, also dd moves cursor
      to previous row. That should not happend either
- [x] Highlighting does not update with timer (only when pressing key)
- [x] Really want "rename_file" functionality
- [x] Also really want that the locator updates when there is changes to files
- [x] Scroll-bar to show location in file
- [ ] Sometimes selection is active when not in visual mode. For example when
      pasing (maybe when pasting in visual mode or normal mode)
      - [ ] Fix that
      - [ ] Make so that changing mode and pressing escape always resets selection
- [x] When trying to build and the build directory does not exist, it does not
      continue (a build configures ${BUILD_DIR} first; working dirs are
      created)
- [x] .medit.json does not reload when changed. Fix that
- [ ] Maybe sessions that reopens files when project is closed
- [x] Build before running
- [ ] Locator performance is really bad when opening large project
- [x] Make ctrl+c work again
- [x] restart_medit: start the same program again ("reload window")
- [x] Autosave ("autosave": "on"), and failed saves shown in the status line
- [ ] Autocreate settings file with default settings to help user
- [ ] When using git blame. Copy the formatting from the original document to the blamed document
- [x] git blame of the cursor's line in the status line ("git_blame",
      toggle_git_blame), where the window is wide enough
- [x] Create interaction for open previous projects
    - [ ] Save information about window layout, zoom and other things in the project. The project should be saved somewhere in the home folder.
- [x] "List-tool" that creates lists, then checklists and then checks the list (ctrl+l or just space in normal mode in markdown files)
- [ ] List issues in current document/on current line in console so they are more readable
- [x] Include all files that is recognized by git
- [ ] Interaction for listing and opening any buffer that is loaded into memory
    - [ ] Links between interactions with  `[[]]`  syntax
- [ ] Add checkbocks asking if you want to push in commit interaction
- [x] Back/forward reach diff views (open buffers without a file) and skip
      deleted files
- [x] Back/forward positions should follow edits (lines inserted or removed
      above a position move it), like the diagnostics do
- [x] F2 in a diff view opens the file on the line under the cursor
- [x] The locator lists every file, also when the tree shows the changed ones
      
## Bugs
- [x] When open a file where there is no project/.git, the program freezes
- [ ] Segmentation fault when using goto symbol on std::numeric::pi
- [x] Move cursor to the left when exiting input mode (like regular vim)
- [x] When creating a new file and saving it, it does not show up in the quick open bar
- [x] When scrolling horizontally, selection is not moved like it should
- [x] The selection is not shown on the wrapped rows of a long line
      (BufferView::drawSpecial mixed up screen rows and buffer lines)
- [x] Wrapped rows lost characters at the right edge in files with 100 or
      more lines (the wrap used an old width of the line numbers)
- [x] Wrapping counts characters, not terminal columns: lines with
      double-width characters (e.g. Japanese) are cut off (the editor now
      counts columns for wrapping, the cursor, clicks, scrolling and tabs)
- [ ] Check wide characters in the GUI: they should take two cells
- [x] Global medit settings (~/.config/medit/settings.json), between the
      project's .medit.json and the defaults: tab_width, vertical_movement
- [ ] toggle_vertical_movement could save to the global settings; now it
      lasts until the setting changes or medit restarts
- [x] Watch ~/.config/medit/settings.json, also for edits outside the
      settings window (if the directory exists when the project's file
      list is first watched or changes)
- [x] A settings window for the project's .medit.json (the settings
      command; the settings are described in settingsSchema)
- [x] The settings window's Global tab (Tab switches)
- [x] Escape takes a second in the terminal (ncurses' ESCDELAY)
- [x] debug.working_dir is created if it does not exist, and is relative
      to the project root (it was relative to where medit started)
- [ ] A working directory for build and run too (now they run in the root
      and change directory in the command, like "mkdir -p build/default ;
      cd build/default ; ..."), created when missing
- [ ] End in tmux comes as Escape and "[4~" in the terminal version: the 4
      is taken as a count. Seen with TERM=xterm-256color inside tmux, which
      may not match tmux's own terminal type; check in a real terminal
- [ ] Per-buffer indentation: a buffer's own tab width (and indentation)
      over the project's, from the file (.editorconfig, or guessed from its
      indentation) or a command; kept on the Buffer so that all its views
      agree. Possibly per file type too (Makefiles, Go)
- [ ] Wrapped rows keep the line's indentation (like vim's breakindent),
      so that wrapped code is easier to read. The extra spaces are only
      drawn, not in the text: the wrap, cursor, clicks and selection drawing
      must count them (BufferView). Cap the indentation (e.g. half the
      width) so that deeply indented lines still have room; optional
      setting, possibly with a marker (showbreak)
- [x] Without a language server (no clangd), opening a .cpp file opens the
      console with "Failed to initialize lsp plugin" and the editor stops
      getting keys
- [ ] p and P do not work in visual mode (should replace the selection)
- [ ] Ctrl+X in visual mode stays in visual mode
- [ ] Back history does not update when file is changed. Maybe make some way to update the cursor from revisions that could also be used for networking.
- [x] Priority soon: the threading in NCursesScreen. Problems show when
      scrolling a lot. The screen queues every draw as a task with its own
      copy of the text for the terminal thread (see the TODO in
      NCursesScreen::draw)
- [x] The changed files in the project tree did not follow edits in
      directories without changes (only their directories were watched)
- [x] Diff views follow their file (GitDiffFile, refreshGitDiffs)
- [ ] Opening a diff (showGitDiff) still runs git on the GUI thread; the
      updates after it run on the job thread


- [ ] Mark where on the line a annotation from lsp occucrs
- [ ] Option to show annotiation in tab below editor
    - [ ] When showing it center annotation from the current line
- [ ] Quicklist, consider using inheritance instead of function pointers for clarity
- [ ] Opened files interactions where you can view, goto and close (by deleting lines) opened buffers.
