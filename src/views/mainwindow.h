#pragma once
#include "core/meditlog.h"
#include <string_view>
#include <tuple>

#include "text/displaycolumns.h"

#include <optional>

#include "interactionhandling.h"
#include "meditfwd.h"
#include "script/jumplist.h"
#include "script/localenvironment.h"
#include "text/search.h"
#include "views/fileswitcher.h"
#include "views/mainwindowlayout.h"
#include "views/popup.h"
#include "views/quicklist.h"
#include "views/sidebar.h"
#include "views/welcomeview.h"
#include "views/window.h"
#include <chrono>
#include <map>
#include <memory>

struct MainWindow : public Window {
    IScreen &_screen;
    std::vector<std::shared_ptr<Editor>>
        _editors; // Shared ptr to allow for weak ptr
    InteractionHandling _interactions;
    std::shared_ptr<LocalEnvironment> _env;
    std::shared_ptr<Editor> _console;
    std::shared_ptr<Locator> _locator;
    std::shared_ptr<FileSwitcher> _fileSwitcher;
    std::shared_ptr<CommandPalette> _commandPalette;
    std::shared_ptr<CompleteView> _completeView;
    /// Shown over everything and gets every key, see showPopup.
    std::shared_ptr<Popup> _popup;
    /// The popup of the palette or the locator, while it is shown.
    std::weak_ptr<Popup> _listPopup;
    /// The list of showChoice(), kept until the next one.
    std::shared_ptr<QuickList> _choice;
    size_t _autosaveTimer = 0;
    /// A split that was closed, until the next key (see closeEditor).
    std::shared_ptr<Editor> _closedEditor;

    /// The last search, for find_next and the next find bar.
    std::string _lastQuery;
    SearchOptions _lastOptions;
    /// Which F8 goes through.
    enum class NextKind {
        Annotations,
        Matches, ///< Of the last find bar's query
        Results, ///< Of the last results view
    } _nextKind = NextKind::Annotations;
    std::string _lastFiles; ///< The last find in project's file filter
    std::string _lastReplacement;
    int _vimSearch = 0; ///< While showVimSearch opens the bar
    /// The queries searched for, the oldest first (Alt+Up in the bar).
    std::vector<std::string> _searchHistory;
    void rememberQuery(const std::string &query);
    std::weak_ptr<Buffer> _lastResults;
    std::weak_ptr<class BufferSwitcher> _bufferSwitcher;
    size_t _switchTimer = 0;
    size_t _switchGeneration = 0;
    /// How long after the last Ctrl+Tab the choice is taken.
    std::chrono::milliseconds _switchDelay{1000};
    /// Instead of autosave_delay when set (for tests, which cannot wait
    /// seconds).
    std::optional<std::chrono::milliseconds> _autosaveDelay;
    void restartSwitchTimer();
    /// Shows `buffer` in the current editor and forgets the switcher.
    void finishSwitch(std::shared_ptr<Buffer> buffer);
    /// Files whose last save failed, and why.
    std::map<std::filesystem::path, std::string> _saveErrors;
    /// Expires with the window; timer tasks check it.
    std::shared_ptr<int> _alive = std::make_shared<int>();
    /// While the target list is shown: updates it when the targets change.
    std::shared_ptr<void> _targetsChanged;
    SideBar _sidebar{this};
    MainWindowLayout _layout;
    bool _sidebarRequested = false;
    std::shared_ptr<void> _projectFiles; // Subscription to the file list
    std::shared_ptr<void> _fileChanges;  // ... and to changes on disk
    bool _paletteFromSidebar = false;
    /// A command from the palette opened in the tree is running.
    bool _commandFromSidebar = false;
    size_t _split = 10; // The console's preferred rows, with its separator
    size_t _sidebarWidth = MainWindowLayout::defaultSidebarWidth;
    size_t _tabWidth = defaultTabWidth;
    bool _verticalByColumn = true;
    /// The settings' values last applied, to apply only changes.
    std::optional<size_t> _appliedTabWidth;
    std::optional<std::string> _appliedVerticalMovement;
    std::optional<std::string> _appliedGitBlame;
    std::optional<std::string> _appliedKeymap;
    std::optional<std::string> _keymapOverride;
    /// The start screen, and the buffer and revision it was shown for.
    std::unique_ptr<WelcomeView> _welcome;
    std::weak_ptr<Buffer> _welcomeBuffer;
    long _welcomeRevision = 0;
    /// Until when the bottom row says how to get vim back (human mode).
    std::chrono::steady_clock::time_point _humanHintUntil;
    /// How long that hint shows; shorter in tests.
    std::chrono::milliseconds _humanHintDuration{8000};
    /// Human mode or vim's modes in every editor, from now on.
    void applyKeymap(bool human);
    bool _human = false;

    /// The console's tabs (docs/console-tabs-design.md): one output each
    struct ConsoleTab {
        std::string name;  ///< "build": what commands and code call it
        std::string label; ///< "Build": on the bar
        std::vector<std::string> channels; ///< The log's channels shown here
        std::shared_ptr<Buffer> buffer;
        bool always = false; ///< On the bar before it has had output
        bool used = false;   ///< Has had output, or was shown
        bool unread = false; ///< Output since it was last shown
        bool error = false;  ///< ... and some of it an error
    };

    /// What this window shows and allows (docs/embed-design.md): all of it
    /// by default, as medit on its own; an editor on a web page less.
    struct Options {
        bool sidebar = true;     ///< The file tree can be shown
        bool console = true;     ///< The console can be shown
        bool statusLine = true;  ///< The bottom row
        bool lineNumbers = true; ///< In the editors
        bool palette = true;     ///< Ctrl+P
        /// Kept to the document it shows now: nothing else is opened
        bool ownDocument = false;
        bool lockKeymap = false; ///< No switching between vim and human
        /// Its document can be read, selected and copied, not changed
        bool readOnly = false;
    };

    bool _sharedSession = false;
    bool _sharedSessionGuest = false;
    std::function<void(Buffer &)> _onSave;
    std::function<bool(const std::filesystem::path &, int, int)>
        _onOpenElsewhere;
    std::function<void()> _onEscape;
    Options _options;
    /// With Options::ownDocument: the document it is kept to
    std::filesystem::path _ownDocument;
    std::vector<ConsoleTab> _consoleTabs;
    size_t _currentConsoleTab = 0;
    /// Where each shown tab is on the bar: first column, end, index
    std::vector<std::tuple<size_t, size_t, size_t>> _consoleTabSpans;
    ConsoleTab *consoleTab(std::string_view name);
    void createConsoleTabs();
    void drawConsoleBar(IScreen &screen);
    size_t _userId = 0;
    std::string _userName;
    /// The other users' cursors in each editor's buffer, before drawing
    void showOthers();
    std::function<void()> _onQuit;
    bool _gitBlame = false; ///< In the status line (git_blame)

    /// A drag that started on a divider.
    enum class Drag {
        None,
        Sidebar, // The tree's divider: sideways resizes, up and down scrolls
        Console, // The line above the console: resizes it
        Editor,  // Text: selects from where the button went down
    };
    Drag _drag = Drag::None;
    int _dragStartX = 0;
    /// Drag::Editor: which editor, where it started, and whether the
    /// selection has begun (the mouse has left the first character).
    size_t _dragEditor = 0;
    Position _dragFrom;
    bool _dragSelecting = false;
    /// Arrow keys resize the panels until Enter or Escape.
    bool _resizingPanels = false;
    FString _splitString;
    IKeySink *_inputFocus = nullptr;
    std::vector<std::weak_ptr<Buffer>> _buffersToUpdate;
    size_t _currentEditor = 0;
    bool _shouldRedraw = true;

    FString _statusMessage;
    size_t _statusTimerHandle = 0;

    JumpList _jumpList;

    MainWindow(const MainWindow &) = delete;
    MainWindow(MainWindow &&) = delete;
    MainWindow &operator=(const MainWindow &) = delete;
    MainWindow &operator=(MainWindow &&) = delete;

    MainWindow(CoreEnvironment &core, IScreen &screen, ThreadContext &context);

    ~MainWindow() override;

    JumpList &jumpList() {
        return _jumpList;
    }

    //! Set width and height to refresh but keep old size
    void resize(size_t width = 0, size_t height = 0);

    //! @see IView
    void draw(IScreen &screen) override;

    //! @see IKeySink
    void updateCursor(IScreen &screen) const override;

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;

    void updateLocatorBuffer();

    /// Try to open a file
    /// @return false if failed
    bool open(std::filesystem::path path,
              std::optional<int> x = {},
              std::optional<int> y = {});

    /// Shows `popup` over the editors until it closes. It gets every key
    /// and click meanwhile. A popup already shown is closed first.
    void showPopup(std::shared_ptr<Popup> popup);

    Popup *popup() const {
        return _popup.get();
    }

    /// The file a command on "the selected file" is for: the one selected in
    /// the tree if it has the focus (or the palette was opened there), else
    /// the current editor's. Empty for a directory or a buffer without a
    /// file on disk.
    std::filesystem::path selectedFile() const;

    /// Asks whether to delete selectedFile(), and does (remove_file).
    void askToRemoveFile();

    /// With "autosave": "on", saves the changed files a while after the
    /// last edit; called after each edit.
    void scheduleAutosave();
    /// Saves every changed buffer with a file that is in sync with the
    /// disk (not a conflict, which would be overwritten).
    void autosave();
    /// A save of `path` failed (`why`), or succeeded: shown in the status
    /// line until it is saved.
    void saveFailed(const std::filesystem::path &path, std::string why);
    void saved(const std::filesystem::path &path);
    /// What is not saved and why, for the status line; empty if nothing.
    std::string saveProblems() const;

    /// next_buffer / previous_buffer (Ctrl+Tab, Ctrl+Shift+Tab,
    /// Ctrl+PageDown, Ctrl+PageUp): shows the recent buffers and moves the
    /// choice by `step`; the chosen buffer is shown a second after the last
    /// switch key, or at once on Enter.
    void switchBuffer(int step);

    /// show_annotations: the errors, warnings and notes of the open files,
    /// the current one first, in a list to go to.
    void showAnnotations();
    /// next_annotation / previous_annotation (F8, Shift+F8): the cursor to
    /// the next or previous error, warning or note in the file, around the
    /// ends.
    void gotoAnnotation(int step);

    /// find (Ctrl+F): the find bar over the current editor; replace
    /// (Ctrl+H) with a row for the replacement.
    void showFindBar(bool replace = false);
    /// vim's / (forward, 1) and ? (-1): the find bar from the cursor; Enter
    /// goes to the match and closes it, Escape puts the cursor back. n and N
    /// go on with it, and replace (Ctrl+H) starts with its query.
    void showVimSearch(int direction);
    /// find_next / find_previous: the next or previous match of the last
    /// query from the cursor, around the ends; the find bar if there is none.
    void findNext(int step);
    /// F8 / Shift+F8: through the matches of the last search, the results
    /// of find in project or references, or the annotations, whichever was
    /// used last.
    void next(int step);
    /// find_in_project (Alt+F): the query, the options and a file filter.
    void showFindInProject();
    /// Opens the result on the results view's line `line` (Enter, F2 in a
    /// results view).
    bool openResult(Editor &view, size_t line);
    /// find_references (F12): the usages of the symbol under the cursor from
    /// the language server, else the word in the project.
    void findReferences();
    /// replace in a results view: asks what to replace its results with.
    void showReplaceResults(class ResultsFile &results);
    /// Opens result `index` where it is now.
    void openResultAt(class ResultsFile &file, size_t index);
    /// next_result / previous_result: the next or previous result of the
    /// last results view.
    void gotoResult(int step);

    /// toggle_bookmark (Alt+B): a bookmark on the cursor's line, or none.
    void toggleBookmark();
    /// next_bookmark / previous_bookmark (Alt+N, Alt+P) in the file.
    void gotoBookmark(int step);

    /// restart_medit: starts medit again, the same program with the same
    /// arguments (also a rebuilt one); asks first if anything is unsaved.
    void askToRestart();

    /// Shows `list` (the palette, the locator) in a popup. `cancelled` runs
    /// if the popup closes without the list's callback.
    void showListPopup(std::shared_ptr<QuickList> list,
                       FString title,
                       std::function<void()> cancelled);
    void closeListPopup();

    /// In the status line: the configuration, if there are several.
    std::string buildStatus() const;

    /// The editors of the window (not the console).
    const std::vector<std::shared_ptr<Editor>> &editors() const {
        return _editors;
    }

    /// select_target: the program or test that F5 debugs, Ctrl+F5 runs and
    /// test_current tests.
    void selectTarget();

    /// select_configuration: which of the project's configurations is used.
    void selectConfiguration();

    /// Shows the rows from `populate` in a list popup to choose one of.
    /// `chosen` gets the chosen row's value; it is not called on Escape.
    void showChoice(FString title,
                    std::function<std::vector<QuickListItem>()> populate,
                    std::function<void(std::string)> chosen);
    /// Reads the rows of the choice shown again (they changed), if any.
    void updateChoice();

    Editor *currentEditor() override;

    void resetFocus();

    void switchEditor();

    void paste(std::string text);

    bool mouseDown(int x, int y) override;
    /// A move with the button held, after mouseDown.
    bool mouseMove(int x, int y);
    bool mouseUp(int x, int y);
    /// The mouse wheel at (x, y), `steps` up (positive) or down: scrolls the
    /// editor, the tree or the console under it ("wheel_lines" a step, or
    /// exactly `lines` if given: a finger's drag), or moves the selection of
    /// a popup's list.
    void mouseWheel(int x, int y, int steps, int lines = 0);

    /// Lets the arrow keys resize the tree (left, right) and the console
    /// (up, down) until Enter or Escape.
    void startResizingPanels();
    /// Changes the tree's width and the console's rows by the given amounts,
    /// within what the window allows.
    void resizePanels(int sidebarColumns, int consoleRows);
    void copy(bool shouldCut);

    // Window management ----------

    //! Queue up that the window should be redrawn
    //! Sets _shouldRedraw = true and force guithread to work
    void triggerRedraw() override;

    /// Redraw screen if _shouldRefraw is true
    void refreshScreen();

    IEnvironment &env() override {
        return *_env;
    }

    IWindow *window() override {
        return this;
    }

    InteractionHandling &interactions() {
        return _interactions;
    }

    void updateTitle();

    /// Places the popup over the editors.
    void placePopup();
    /// Forgets the popup if it has closed. @return true if it had.
    bool dropClosedPopup();

    /// Opens a file chosen from the project's file list (the tree or the
    /// locator). With the changed-in-Git source, shows its diff instead.
    void openProjectFile(const std::filesystem::path &path);

    /// Shows the project's current file list, and its source, in the tree.
    void updateSidebarFiles();

    /// Stops showing `buffer` in the editors that show it.
    void bufferClosed(const Buffer &buffer);

    void statusMessage(FStringView str);

    // Commands --------------------
    void escape();
    /// Shows the console, and with `focus` gives it the keys.
    void showConsole(bool focus = true);

    ///! Create a new editor
    void splitEditor();

    /// Applies the project's editor settings (tab width, how j/k keep the
    /// column) to the editors and the console, when they changed.
    void applyEditorSettings();
    /// Writes `key` to the global settings for the next start; what to add
    /// to a status message if it could not, or the project sets it.
    std::string keepGlobalSetting(std::string_view key,
                                  const std::string &value);
    void applyEditorSettings(Editor &);
    /// Switches j/k between keeping the screen column and the character
    /// position, until the setting changes. Not saved (TODO: global
    /// settings).
    void toggleVerticalMovement();
    /// Shows who changed the cursor's line in the status line, or not; kept
    /// in the global settings ("git_blame").
    void toggleGitBlame();
    /// Vim's modes or human mode ("keymap"), kept in the global settings.
    void switchVimMode();
    /// Whether this window's editors are in human mode rather than vim's.
    /// Each window has its own (each user of a shared session).
    bool isHuman() const {
        return _human;
    }
    /// The start screen over the current editor, until anything changes
    /// there (see WelcomeView); for a start without a file.
    void showWelcome();
    /// The file location under the console's cursor ("main.cpp:120:5"),
    /// opened if the file exists. @return whether there was one.
    bool openConsoleLocation();
    /// Drag::Editor: the selection from where the drag started to `x`, `y`.
    bool dragSelect(int x, int y);
    /// Whether the start screen is shown now.
    bool isWelcomeShown();
    /// What quitting does (quit, closing the last buffer, Ctrl+Q): ends this
    /// user's session, as set by main. Without it medit quits.
    void onQuit(std::function<void()> f) {
        _onQuit = std::move(f);
    }
    void quit();

    /// This window's user (main gives each an id), for sharing
    /// Also shows this window to the others (CoreEnvironment::presence)
    void userId(size_t id);
    /// The name the others see (a guest's, from asking to be let in)
    void userName(std::string name);
    size_t userId() const {
        return _userId;
    }
    /// Shows the tab (in the console, when the console is shown)
    void showConsoleTab(std::string_view name);
    /// To the next (1) or previous (-1) tab on the bar
    void nextConsoleTab(int direction);
    /// A line on a tab ("build", "application", "git"...); a hidden tab
    /// gets a mark
    void consoleWrite(std::string_view name, FString line);
    /// The tab's buffer (the current one's for an unknown name)
    Buffer &consoleBuffer(std::string_view name);
    bool isConsoleBuffer(const Buffer &buffer) const;
    /// A log message: to the status line, or the tab of its channel
    void logMessage(const LogMessage &message);
    /// Whether this window may open or write `path`: a guest of a shared
    /// session only inside the project, unless share_outside_project is on.
    /// When not, says so, with `what` ("open", "rename_file") first.
    bool mayUse(const std::filesystem::path &path, std::string_view what);
    /// Whether this window may restart medit (a guest would restart it for
    /// everyone); when not, says so
    bool mayRestart(std::string_view what);
    /// What this window's files go through: the core's, or for a guest of a
    /// shared session one kept to the project (see RestrictedFileSystem),
    /// unless share_outside_project is on
    IFileSystem &fileSystem();
    bool isSharedSessionGuest() const {
        return _sharedSessionGuest;
    }
    /// A guest of a shared session: the server's messages are not for them
    void sharedSessionGuest(bool guest) {
        _sharedSessionGuest = guest;
    }

    void options(Options options);
    const Options &options() const {
        return _options;
    }

    /// An event from its screen: a key, the mouse, pasted text, a new size
    void handleEvent(const Event &event);

    /// Called when the user saves a buffer (not by autosave): an editor on
    /// a web page hands the text to the page (docs/embed-design.md)
    void onSave(std::function<void(Buffer &)> f) {
        _onSave = std::move(f);
    }

    /// With Options::ownDocument: another file this window would open (go
    /// to definition) goes to `f` (path, column and line from 0) instead
    /// of being refused, for the page to show it (docs/embed-design.md)
    void onOpenElsewhere(
        std::function<bool(const std::filesystem::path &, int, int)> f) {
        _onOpenElsewhere = std::move(f);
    }

    /// Escape with nothing to cancel, with human keys (not vim's, where
    /// Escape in normal mode is pressed all the time): for an embedded
    /// editor, to leave it
    void onEscape(std::function<void()> f) {
        _onEscape = std::move(f);
    }
    void userSaved(Buffer &buffer) {
        if (_onSave) {
            _onSave(buffer);
        }
    }

    /// The current editor shows the lounge, the buffer everyone in a shared
    /// session starts in (CoreEnvironment::lounge)
    void showLounge();

    /// share / stop_sharing (see ISharing)
    void share();
    void stopSharing();
    /// Asks whether to let `who` into the shared session; `answer` gets
    /// true to let them in. Escape leaves them waiting.
    void askToLetIn(std::string who,
                    std::string message,
                    std::function<void(bool)> answer);
    /// Puts `text` on the clipboard of this window's screen
    void copyToClipboard(std::string text);

    /// One of several users of a shared session (medit --host): toggles
    /// such as switch_vim_mode are this window's own, and are not written to
    /// the global settings, which are the host's and apply to every window.
    void sharedSession(bool shared) {
        _sharedSession = shared;
    }
    /// The keymap for this session whatever the settings say (--keymap,
    /// ?vim=false in the browser): "vim" or "human".
    void keymapOverride(std::string keymap);

    /// close_split (close_editor): closes the current split; the others get
    /// its room. @return false if it is the only one
    bool closeEditor();
    /// Closes the split showing `editor`. @return false if it is the only
    /// one, or not a split
    bool closeEditor(Editor &editor);

    void gotoDefinition();

    /// User request to format file
    void format();

    /// User want to auto complete
    void autoComplete();
    /// After `key` was typed in an editor: the completion, if it is one of
    /// the completion source's trigger characters (a language server's ".")
    void completeOnTrigger(const KeyEvent &key);

    /// What the note at the cursor shows (showInfo)
    enum class InfoKind {
        None,
        Hover,     ///< About what is under the cursor; gone with a key
        Signature, ///< The call being typed; stays while typing
    };

    /// A note over the current editor at the cursor (a language server's
    /// hover information, the signature of the call being typed). It takes
    /// no keys: Escape hides it, a hover also goes with the next key, and a
    /// signature is asked for again as the call is typed (the command
    /// signature_help, see signatureOnTyping).
    ///
    /// requestInfo() when it is asked for: the note is then shown with the
    /// ticket it gives, only if nothing hid it or asked again meanwhile, and
    /// at the cursor's place then, in that editor.
    [[nodiscard]] size_t requestInfo(InfoKind kind);
    void showInfo(InfoKind kind, std::vector<FString> lines, size_t ticket);
    void hideInfo();
    InfoKind infoKind() const {
        return _info.kind;
    }
    /// Changes when the note is hidden or asked for again: an answer is for
    /// the note only while it is the one requestInfo gave
    size_t infoTicket() const {
        return _info.ticket;
    }

private:
    /// After `key` was typed in an editor: ( and , ask for the call's
    /// signature (the command signature_help), and typing goes on asking
    /// while it shows; ) hides it
    void signatureOnTyping(const KeyEvent &key);

    void drawInfo(IScreen &screen);

    /// The editor the note was asked in, if it is still the current one and
    /// shows the same file
    Editor *infoEditor();

    struct Info {
        InfoKind kind = InfoKind::None;
        /// Asked for, not yet answered
        InfoKind pending = InfoKind::None;
        std::vector<FString> lines;
        Position anchor; ///< In the buffer: where it was asked for
        size_t ticket = 0;
        /// Where the last request was made
        std::weak_ptr<Editor> editor;
        const Buffer *buffer = nullptr; ///< Only compared, never used
        Position requestedAt;
    } _info;

public:
    void showLocator();

    void showFileSwitcher();

    void showCommandPalette();

    void toggleSidebar();
    void focusSidebar();
};
