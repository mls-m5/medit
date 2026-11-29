# Search: in the file, in the project, and references

Status: steps 1–7 implemented (approved: the keys below, every match shown
through annotation kinds, PCRE2). Not yet: results that stream in, results'
positions that follow edits, replace, search history.

## Goals

1. **Find in file**: a small search bar at the top of the editor that finds
   as you type, without changing how the editor looks otherwise.
2. **Find in project**: search every project file, with options for case,
   whole words and regular expressions, and a list of results to jump
   through.
3. **Find references**: the usages of the symbol under the cursor from the
   language server, in the same list of results.

## One search engine

All three searches share a small engine in `src/text/search.{h,cpp}`, with
no views, so that it is easy to test:

```cpp
struct SearchOptions {
    bool matchCase = false;  ///< Else "abc" also finds "ABC"
    bool wholeWord = false;  ///< Only where the match is not inside a word
    bool regex = false;      ///< The query is an ECMAScript regex (std::regex)
};

struct SearchMatch {
    size_t line = 0;
    size_t begin = 0; ///< In characters (FChar), as Position.x
    size_t end = 0;
};

/// The matches of `query` in `text`, at most `limit`. An invalid regex
/// gives no matches and `error` says why.
std::vector<SearchMatch> findAll(std::string_view text,
                                 std::string_view query,
                                 const SearchOptions &options,
                                 size_t limit,
                                 std::string &error);
```

- Matching is done per line. A regex cannot match across lines, as in most
  editors' default search.
- Without `matchCase`, letters are compared case-folded, also non-ASCII
  ones (å, Ä): the text is UTF-8, and the matches are given in characters,
  as `Position` counts them, not in bytes.
- The plain search is a simple substring search, which is fast. `std::regex`
  is slow but has no dependency. It can be replaced later without changing
  the interface.

## Find in file

```text
 ┌ src/views/editor.cpp ─────────────────────────────────────────────────┐
 │ 120  void Editor::draw(IScreen &screen) {     ┌─────────────────────────────┐
 │ 121      if (!visible()) {                    │ draw▏     Aa  ab  .*   3/17 │
 │ 122          return;                          └─────────────────────────────┘
```

- **Ctrl+F** opens a one-line bar in the top right corner of the current
  editor, over the text (not above the editor, so that the layout does not
  move). It is a `Popup` with a `TextField` and three toggles: case,
  whole word, regex. The selection, if there is one on a single line,
  is the first query.
- Typing finds the first match from the cursor, selects it and scrolls to
  it; `3/17` says which match it is. An invalid regex is shown in red in the
  bar instead of the count.
- **Enter** or **Down** goes to the next match, **Up** to the previous; at
  the end it wraps, and the bar says so.
- **Alt+C**, **Alt+W** and **Alt+R** toggle case, whole word and regex, as
  in VS Code; a click on the toggle too.
- **Escape** closes the bar and leaves the cursor and the selection at the
  match; Ctrl+W closes it too, as all popups.
- After closing: `find_next` and `find_previous` (F8 and Shift+F8, see the
  questions) go on with the last query. Vim's `n`, `N`, `/` and `?` can use
  the same engine later.
- The popup needs a placement of its own: `MainWindow::placePopup` centres
  every popup today. A popup gets an anchor (centre, or the top right of a
  view), and the bar stays where it is when the window is resized.

### Showing every match (needs approval)

Selecting the current match needs no change in how buffers are drawn.
Marking **every** match on the screen, as most editors do, needs a change
in `BufferView::draw`, which is performance-sensitive. The proposal is to do
it with the annotation kinds proposed for breakpoints and diagnostics (a
sign column and kinds that plugins register; not written down as a design
yet): the matches become annotations with a background color
and no sign, so that one mechanism draws errors, breakpoints and search
hits. Until that is approved, only the current match is shown.

## Find in project

```text
 ┌─ Find in project ─────────────────────────────────────────────┐
 │ Find        draw▏                                             │
 │ Files       src/**/*.cpp, !lib/**                             │
 │ Match case  [ ]   Whole word  [x]   Regex  [ ]                │
 │                                                               │
 │ Enter search  Tab next field  Esc close                       │
 └───────────────────────────────────────────────────────────────┘
```

- `find_in_project` (palette, and a key, see the questions) opens a form
  (the existing `Form`) with the query, a files filter and the options. The
  last values are kept for the next time; a selection is the first query.
- **Files**: globs separated by commas, `!` excludes; empty is every
  file. The files are the project's (the files Git knows about, see
  `Project::allFiles()`), so `build/` and ignored files are left out by
  themselves.
- The search runs on the job thread and does not stop the editor:
  - open buffers are searched in their current text, also unsaved; other
    files are read from disk;
  - binary files (a NUL byte in the first 8 KB) and files over 4 MB are
    skipped;
  - at most 10 000 matches; the results say if there were more;
  - a new search stops the one before.
- The results stream into the results view (below) as files are done.

## The results view

One read-only view for find in project and for references, like the diff
views (`showReadOnly`):

```text
Find "draw" in 214 files: 37 matches in 9 files (whole word)

src/views/editor.cpp
   120:5   void Editor::draw(IScreen &screen) {
   131:17      _bufferView.draw(screen);
src/views/popup.cpp
    44:11  void Popup::draw(IScreen &screen) {
```

- The query is highlighted in each line, with the colors the view already
  keeps (`FString` formats).
- **Enter** or **F2** on a result opens the file at the match, as F2 in a
  diff view does (`gotoDefinition` checks for a results file, as it checks
  for `GitDiffFile`). Back (Alt+Left) returns to the list.
- `next_result` and `previous_result` (F8, Shift+F8 when no find bar was
  used last) jump through the results without the list in front.
- Each search gets its own view, named by the query ("Find: draw",
  "References: Editor::draw"); a new search for the same query replaces it.
- The positions of results follow edits of open buffers (`TrackedPosition`),
  so that the list stays right while you fix the matches one by one.

## Find references

- The LSP request `textDocument/references` (with `includeDeclaration`)
  is added to `lib/lsp-client` (`ReferenceParams` in `requests.h`; the
  client is part of this repository now).
- `INavigation` gets `findReferences(env)`; the LSP plugin implements it.
- `find_references` (palette, and a key, see the questions) shows the
  locations in the results view: the text of each line is read from the
  open buffer or from disk, on the job thread.
- No language server for the file: the command says so, and offers a whole
  word find in project for the word under the cursor instead.

## Plan

Each step is a commit with tests:

1. The search engine: plain, case-folded (UTF-8), whole word, regex,
   limits and errors.
2. Popup anchors, and the find bar: incremental search, next/previous,
   the toggles, Escape.
3. `find_next` and `find_previous` after the bar is closed.
4. The results view: format, Enter/F2, next/previous result, positions that
   follow edits.
5. Find in project: the form, the file filter, the search on the job
   thread with open buffers, limits and cancelling.
6. Find references: the LSP request, `INavigation`, the command.
7. (With approval) every match shown in the editor, through annotation
   kinds.

Later: replace in the file and in the project (Ctrl+H), search history
(Up in the empty field), and a faster regex engine if `std::regex` is too
slow on large projects.

## Questions for the operator

1. **Keys.** Terminals cannot send Ctrl+Shift+F, Shift+F12 and some others.
   Proposal:
   - Ctrl+F: find in file;
   - Alt+F: find in project;
   - F12: find references;
   - F8 / Shift+F8: next / previous match or result.

   Shift+F8 reaches the editor in xterm-like terminals, but not in all.
2. **Every match shown** (step 7): may `BufferView::draw` be changed for
   it, through the annotation kinds proposed for breakpoints?
3. **Case**: plain "match case" toggle (the proposal), or smart case as in
   vim (`smartcase`: a query with a capital letter matches case)?
4. **Regex flavour**: `std::regex` ECMAScript (the proposal: no
   dependency), or PCRE2/RE2 as a new dependency for speed?
