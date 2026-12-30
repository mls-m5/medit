
#include "views/mainwindow.h"
#include "completion/icompletionsource.h"
#include "core/context.h"
#include "core/coreenvironment.h"
#include "core/ijobqueue.h"
#include "core/isharing.h"
#include "core/itimer.h"
#include "core/logtype.h"
#include "core/meditlog.h"
#include "core/plugins.h"
#include "files/config.h"
#include "files/diskcheck.h"
#include "files/project.h"
#include "files/restrictedfilesystem.h"
#include "files/settingsschema.h"
#include "files/unsavablefile.h"
#include "help.h"
#include "main.h"
#include "modes/humanmode.h"
#include "modes/insertmode.h"
#include "modes/mode.h"
#include "modes/normalmode.h"
#include "modes/vim/vimmodes.h"
#include "modes/vim/vimstate.h"
#include "navigation/inavigation.h"
#include "screen/iscreen.h"
#include "script/findinproject.h"
#include "script/gitblame.h"
#include "script/gitchanges.h"
#include "script/gitdiff.h"
#include "script/indent.h"
#include "script/localenvironment.h"
#include "script/searchresults.h"
#include "script/staticcommandregister.h"
#include "syntax/basichighligting.h"
#include "syntax/iformat.h"
#include "syntax/palette.h"
#include "text/annotations.h"
#include "text/cursorops.h"
#include "text/cursorrangeops.h"
#include "text/displaycolumns.h"
#include "text/filelocation.h"
#include "text/fstring.h"
#include "text/fstringview.h"
#include "views/bufferswitcher.h"
#include "views/commandpalette.h"
#include "views/completeview.h"
#include "views/controls/controls.h"
#include "views/editor.h"
#include "views/findbar.h"
#include "views/frame.h"
#include "views/locator.h"
#include "views/quicklistcontrol.h"
#include "views/settingswindow.h"
#include <chrono>
#include <filesystem>
#include <json/json.h>
#include <memory>

namespace {

/// The tree's heading for a file source.
std::string sidebarTitle(FileSourceKind kind) {
    return kind == FileSourceKind::Changed ? " Changes" : " Project";
}

StaticCommandRegister MainWindowReg{{
    {"remove_file", [](auto &&env) { env->mainWindow().askToRemoveFile(); }},
    {"restart_medit", [](auto &&env) { env->mainWindow().askToRestart(); }},
    {"settings", [](auto &&env) { showSettings(env); }},
    {"select_configuration",
     [](auto &&env) { env->mainWindow().selectConfiguration(); }},
    {"select_target", [](auto &&env) { env->mainWindow().selectTarget(); }},
    {"find", [](auto &&env) { env->mainWindow().showFindBar(); }},
    {"replace", [](auto &&env) { env->mainWindow().showFindBar(true); }},
    {"find_in_project",
     [](auto &&env) { env->mainWindow().showFindInProject(); }},
    {"find_references", [](auto &&env) { env->mainWindow().findReferences(); }},
    {"next_result", [](auto &&env) { env->mainWindow().gotoResult(1); }},
    {"previous_result", [](auto &&env) { env->mainWindow().gotoResult(-1); }},
    {"find_next", [](auto &&env) { env->mainWindow().findNext(1); }},
    {"find_previous", [](auto &&env) { env->mainWindow().findNext(-1); }},
    {"next", [](auto &&env) { env->mainWindow().next(1); }},
    {"previous", [](auto &&env) { env->mainWindow().next(-1); }},
    {"toggle_bookmark", [](auto &&env) { env->mainWindow().toggleBookmark(); }},
    {"next_bookmark", [](auto &&env) { env->mainWindow().gotoBookmark(1); }},
    {"previous_bookmark",
     [](auto &&env) { env->mainWindow().gotoBookmark(-1); }},
    {"show_annotations",
     [](auto &&env) { env->mainWindow().showAnnotations(); }},
    {"next_annotation",
     [](auto &&env) { env->mainWindow().gotoAnnotation(1); }},
    {"previous_annotation",
     [](auto &&env) { env->mainWindow().gotoAnnotation(-1); }},
    {"command_palette",
     [](auto &&env) { env->mainWindow().showCommandPalette(); }},
    {"focus_sidebar", [](auto &&env) { env->mainWindow().focusSidebar(); }},
    {"focus_editor", [](auto &&env) { env->mainWindow().resetFocus(); }},
    {"split_editor", [](auto &&env) { env->mainWindow().splitEditor(); }},
    {"close_editor", [](auto &&env) { env->mainWindow().closeEditor(); }},
    {"close_split",
     [](auto &&env) {
         if (!env->mainWindow().closeEditor()) {
             env->statusMessage(
                 FString{"close_split: there is no other split"});
         }
     }},
    {"cut", [](auto &&env) { env->mainWindow().copy(true); }},
    {"copy", [](auto &&env) { env->mainWindow().copy(false); }},
    {"escape", [](auto &&env) { env->mainWindow().escape(); }},
    {"show_locator", [](auto &&env) { env->mainWindow().showLocator(); }},
    {"switch_file", [](auto &&env) { env->mainWindow().switchBuffer(1); }},
    {"next_buffer", [](auto &&env) { env->mainWindow().switchBuffer(1); }},
    {"previous_buffer", [](auto &&env) { env->mainWindow().switchBuffer(-1); }},
    {"show_console", [](auto &&env) { env->mainWindow().showConsole(); }},
    {"switch_editor", [](auto &&env) { env->mainWindow().switchEditor(); }},
    {"goto_definition", [](auto &&env) { env->mainWindow().gotoDefinition(); }},
    {"auto_complete", [](auto &&env) { env->mainWindow().autoComplete(); }},
    {"toggle_sidebar", [](auto &&env) { env->mainWindow().toggleSidebar(); }},
    {"toggle_git_blame",
     [](auto &&env) { env->mainWindow().toggleGitBlame(); }},
    {"switch_vim_mode", [](auto &&env) { env->mainWindow().switchVimMode(); }},
    {"console_next_tab",
     [](auto &&env) {
         env->mainWindow().showConsole(false);
         env->mainWindow().nextConsoleTab(1);
     }},
    {"console_previous_tab",
     [](auto &&env) {
         env->mainWindow().showConsole(false);
         env->mainWindow().nextConsoleTab(-1);
     }},
    {"share", [](auto &&env) { env->mainWindow().share(); }},
    {"lounge", [](auto &&env) { env->mainWindow().showLounge(); }},
    {"stop_sharing", [](auto &&env) { env->mainWindow().stopSharing(); }},
    {"help",
     [](auto &&env) {
         // Read-only, named as markdown for its colours.
         showReadOnly(env, "help.md", FString{std::string{helpText()}});
     }},
    {"resize_panels",
     [](auto &&env) { env->mainWindow().startResizingPanels(); }},
    {"toggle_vertical_movement",
     [](auto &&env) { env->mainWindow().toggleVerticalMovement(); }},
}};

} // namespace

MainWindow::MainWindow(CoreEnvironment &core,
                       IScreen &screen,
                       ThreadContext &context)
    : View(nullptr, 100, 100)
    , Window{nullptr}
    , _screen{screen}
    , _editors{}
    , _interactions{*this}
    , _env(std::make_unique<LocalEnvironment>(core, *this, context))
    , _console(std::make_shared<Editor>(this, _env->core().files().create()))
    , _locator(std::make_shared<Locator>(this, core.project()))
    , _fileSwitcher{} // Continue here
    , _commandPalette(
          std::make_shared<CommandPalette>(this, StandardCommands::get()))
    , _completeView(std::make_shared<CompleteView>(
          this, core.plugins().get<ICompletionSource>()))
    , _currentEditor(0) {

    for (int i = 0; i < 1; ++i) {
        _editors.push_back(
            std::make_unique<Editor>(this, _env->core().files().create()));
    }
    _inputFocus = _editors.front().get();

    // Handled in keyPress (they work from the tree and the console too);
    // registered so that the command palette shows them.
    StandardCommands::get().shortcut("toggle_sidebar", KeyEvent{Key::F3});
    StandardCommands::get().shortcut("focus_sidebar", KeyEvent{Key::F6});
    StandardCommands::get().shortcut(
        "show_console", KeyEvent{Key::KeyCombination, 'T', Modifiers::Ctrl});
    StandardCommands::get().shortcut(
        "resize_panels", KeyEvent{Key::KeyCombination, 'G', Modifiers::Ctrl});

    for (auto &editor : _editors) {
        editor->showLines(true);
        editor->showScrollbar(true);
        editor->showHeader(true, _env->core().project().settings().root);
    }
    _console->showLines(false);
    createConsoleTabs();
    _env->console(_console.get());
    applyEditorSettings();
    // The tree and an open locator follow the project's file list, and the
    // editors its settings.
    // Diff views follow the files they show.
    _fileChanges = _env->core().project().subscribeToFileChanges(
        [this](const std::filesystem::path &path) {
            refreshGitDiffs(_env, path);
            refreshLineChangesFor(_env, path);
            forgetBlameFor(path);
        });
    _projectFiles = _env->core().project().subscribeToFiles([this] {
        applyEditorSettings();
        if (_sidebarRequested) {
            updateSidebarFiles();
        }
        if (_locator->visible()) {
            _locator->updateList();
        }
        triggerRedraw();
    });

    // Buffers can be closed from the core, e.g. when their file is deleted,
    // and renamed.
    _env->core().files().subscribeToBufferEvents(
        [this](BufferEvent event) {
            if (event.type == BufferEvent::Close && event.buffer) {
                bufferClosed(*event.buffer);
            }
            else if (event.type == BufferEvent::Open && event.buffer) {
                updateTitle(); // A renamed buffer gets a new path.
                // The lines that differ from HEAD, in the sign column.
                if (event.buffer->file() &&
                    !event.buffer->file()->isReadOnly()) {
                    refreshLineChanges(_env, event.buffer->path());
                }
            }
        },
        nullptr,
        this);
    _env->core().subscribeToLogCallback(
        // Called on any thread, perhaps as this window is destroyed: it
        // touches nothing of the window's until the task on the GUI thread
        // knows it is still there.
        [gui = &_env->context().guiQueue(),
         alive = std::weak_ptr{_alive},
         this](const LogMessage &message) {
            gui->addTask([this, alive, message] {
                if (!alive.expired()) {
                    logMessage(message);
                }
            });
        },
        this);

    {
        auto palette = Palette{};
        palette.load(findConfig("data/oblivion.json"));
        screen.palette(palette);
    }

    _locator->visible(false);
    _locator->mode(createInsertMode());
    _locator->showLines(false);

    _locator->callback([this](auto &&path) {
        _locator->visible(false);
        closeListPopup();
        _inputFocus = currentEditor();
        if (path.empty()) {
            return;
        }
        // The file itself, also with the changed source: diffs are opened
        // from the tree. "main.cpp:120:5": at that line and column.
        if (auto where = _locator->lineNumber(); where.line) {
            open(env().project().settings().root / path,
                 static_cast<int>(where.column.value_or(1) - 1),
                 static_cast<int>(*where.line - 1));
            return;
        }
        open(env().project().settings().root / path);
    });

    _commandPalette->visible(false);
    _commandPalette->mode(createInsertMode());
    _commandPalette->showLines(false);
    _commandPalette->callback([this](auto &&path) {
        _commandPalette->visible(false);
        // Before the command, which may show a popup of its own.
        closeListPopup();
        // Restore the editor before executing, so that a command that moves
        // focus (such as focus_sidebar) has the final say.
        resetFocus();
        if (!path.empty()) {
            // For commands on the selected file (see selectedFile).
            _commandFromSidebar = _paletteFromSidebar;
            StandardCommands::get().namedCommands.at(path).f(_env);
            _commandFromSidebar = false;
        }
        else if (_paletteFromSidebar) {
            focusSidebar();
        }
    });

    _completeView->visible(false);
    _completeView->callback([this](auto &&result) {
        auto editor = currentEditor();
        auto cursor = editor->cursor();
        if (result.item) {
            cursor = applyCompletion(*result.item, cursor);
        }
        else {
            for (size_t i = 0; i < result.erase; ++i) {
                cursor = erase(cursor);
            }
            for (auto c : result.value) {
                cursor = insert(c, cursor);
            }
        }
        editor->cursor(cursor);
        _inputFocus = editor;
    });

    _sidebar.visible(false);
    _sidebar.onOpen([this](const auto &path) {
        resetFocus();
        openProjectFile(path);
    });

    // updateLocatorBuffer();
}

MainWindow::~MainWindow() {
    if (_userId) {
        _env->core().removePresence(_userId);
        _env->core().presenceChanged(_userId);
    }
    _env->core().files().unsubscribeToBufferEvents(this);
    _env->core().unsubscribeToConsoleCallback(this);
}

void MainWindow::bufferClosed(const Buffer &buffer) {
    for (auto &editor : _editors) {
        if (&editor->buffer() != &buffer) {
            continue;
        }
        // Show the buffer it had before, or an empty one.
        if (!editor->closeBuffer()) {
            editor->buffer(_env->core().files().create());
        }
    }
    updateTitle();
}

void MainWindow::resize(size_t w, size_t h) {
    //! Todo: Handle layouts better in the future
    if (w) {
        width(w);
    }
    if (h) {
        height(h);
    }

    _layout =
        MainWindowLayout::calculate(width(),
                                    height(),
                                    _editors.size(),
                                    _sidebarRequested && _options.sidebar,
                                    _env->showConsole() && _options.console,
                                    _split,
                                    _sidebarWidth,
                                    _options.statusLine);
    _sidebar.visible(_layout.sidebarWidth > 0);
    _sidebar.x(0);
    _sidebar.y(0);
    _sidebar.width(_layout.sidebarWidth);
    _sidebar.height(_layout.editorHeight);
    if (!_sidebar.visible() && _inputFocus == &_sidebar)
        resetFocus();

    for (size_t index = 0; index < _editors.size(); ++index) {
        auto &editor = _editors[index];
        editor->x(_layout.editorX(index, _editors.size()));
        editor->y(0);
        editor->width(_layout.editorColumns(index, _editors.size()));
        editor->height(_layout.editorHeight);
    }

    _console->width(width());
    _console->height(_layout.consoleRows > 0 ? _layout.consoleRows - 1 : 0);
    _console->x(0);
    _console->y(_layout.editorHeight + 1);

    // A line above the console, joining the tree's divider where it ends.
    auto split = std::string{};
    for (size_t i = 0; i < width(); ++i) {
        const auto isDivider =
            _layout.sidebarWidth > 0 && i + 1 == _layout.sidebarWidth;
        split += isDivider ? "┴" : "─";
    }
    _splitString = FString{split, Palette::lineNumbers};
    placePopup();
}

void MainWindow::placePopup() {
    if (!_popup) {
        return;
    }
    // In the top right corner of a view (the find bar over an editor).
    if (auto *view = _popup->anchor()) {
        const auto w =
            std::min(_popup->maxWidth() ? _popup->maxWidth() : view->width(),
                     view->width());
        const auto h = std::min(_popup->maxHeight() ? _popup->maxHeight() : 3,
                                view->height());
        _popup->x(view->x() + view->width() - w);
        _popup->y(view->y());
        _popup->width(w);
        _popup->height(h);
        return;
    }
    // Over the editors, or over everything but the status line if they are
    // too small for it.
    auto x = _layout.sidebarWidth;
    auto y = size_t{0};
    auto w = _layout.editorWidth;
    auto h = _layout.editorHeight;
    if (w < 20 || h < 5) {
        x = 0;
        w = width();
        h = height() > 0 ? height() - 1 : 0;
    }
    // Centered when there is more room than it wants.
    if (auto max = _popup->maxWidth(); max && w > max) {
        x += (w - max) / 2;
        w = max;
    }
    if (auto max = _popup->maxHeight(); max && h > max) {
        y += (h - max) / 2;
        h = max;
    }
    _popup->x(x);
    _popup->y(y);
    _popup->width(w);
    _popup->height(h);
}

std::filesystem::path MainWindow::selectedFile() const {
    if (_inputFocus == &_sidebar || _commandFromSidebar) {
        const auto &entries = _sidebar.entries();
        if (_sidebar.current() < entries.size()) {
            const auto &entry = entries.at(_sidebar.current());
            return entry.directory ? std::filesystem::path{} : entry.path;
        }
        return {};
    }
    auto *editor = _editors.at(_currentEditor).get();
    auto *file = editor->file();
    if (!file || file->isReadOnly()) {
        return {};
    }
    return file->path();
}

void MainWindow::askToRemoveFile() {
    const auto path = selectedFile();
    if (path.empty()) {
        statusMessage(FString{"remove_file: no file selected"});
        return;
    }
    if (!mayUse(path, "remove_file")) {
        return;
    }
    auto shown = path;
    const auto &root = _env->project().settings().root;
    if (!root.empty()) {
        if (auto relative = path.lexically_relative(root);
            !relative.empty() && *relative.begin() != "..") {
            shown = relative;
        }
    }
    auto message = "Remove " + shown.string() + "?";
    if (auto buffer = _env->core().files().find(path);
        buffer && buffer->isChanged()) {
        message += "\nIts buffer has unsaved changes, which are lost too.";
    }
    auto question = std::make_shared<Confirmation>(FString{message}, "remove");
    auto popup = std::make_shared<Popup>(this, FString{"Remove file"});
    popup->content(question);
    popup->maxSize(70, question->rows() + 2);
    auto weak = std::weak_ptr{popup};
    question->onAnswer([this, weak, path, shown](bool yes) {
        if (auto popup = weak.lock()) {
            popup->close();
        }
        if (!yes) {
            return;
        }
        auto error = _env->core().files().remove(path, &fileSystem());
        statusMessage(FString{error.empty() ? "removed " + shown.string()
                                            : "remove_file: " + error});
        updateTitle();
        _env->core().project().refresh();
    });
    showPopup(popup);
}

void MainWindow::scheduleAutosave() {
    const auto &settings = _env->core().project().settings();
    if (settings.autosave == "off") {
        return; // On by default.
    }
    auto &context = _env->context();
    context.timer().cancel(_autosaveTimer);
    const auto delay = _autosaveDelay.value_or(std::chrono::seconds{
        settings.autosaveDelay ? settings.autosaveDelay : 2});
    _autosaveTimer = context.timer().setTimeout(
        delay,
        [gui = &context.guiQueue(), alive = std::weak_ptr{_alive}, this] {
            // The timer's thread: the buffers belong to the GUI thread.
            gui->addTask([alive, this] {
                if (!alive.expired()) {
                    _autosaveTimer = 0;
                    autosave();
                }
            });
        });
}

void MainWindow::autosave() {
    for (auto &buffer : _env->core().files().buffers()) {
        auto *file = buffer->file();
        if (!buffer->isChanged() || !file || file->isReadOnly()) {
            continue;
        }
        const auto path = file->path();
        if (buffer->diskState() != DiskState::InSync) {
            saveFailed(path, "changed on disk");
            continue;
        }
        if (buffer->save()) {
            saved(path);
        }
        else {
            saveFailed(path,
                       checkDisk(*buffer) != DiskState::InSync
                           ? "changed on disk"
                           : "could not write");
        }
    }
    updateTitle();
    triggerRedraw();
}

void MainWindow::saveFailed(const std::filesystem::path &path,
                            std::string why) {
    _saveErrors[path] = std::move(why);
    triggerRedraw();
}

void MainWindow::saved(const std::filesystem::path &path) {
    if (_saveErrors.erase(path)) {
        triggerRedraw();
    }
}

std::string MainWindow::saveProblems() const {
    if (_saveErrors.empty()) {
        return {};
    }
    const auto &[path, why] = *_saveErrors.begin();
    auto ret = "not saved: " + path.filename().string() + " (" + why + ")";
    if (_saveErrors.size() > 1) {
        ret += " and " + std::to_string(_saveErrors.size() - 1) + " more";
    }
    return ret;
}

void MainWindow::switchBuffer(int step) {
    if (auto switcher = _bufferSwitcher.lock()) {
        switcher->move(step);
        restartSwitchTimer();
        triggerRedraw();
        return;
    }
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    // This editor's buffers, then the other open ones.
    auto buffers = editor->recentBuffers();
    for (auto &buffer : _env->core().files().buffers()) {
        if (std::find(buffers.begin(), buffers.end(), buffer) ==
                buffers.end() &&
            !isConsoleBuffer(*buffer)) {
            buffers.push_back(buffer);
        }
    }
    // An empty unnamed buffer is not worth going to.
    buffers.erase(
        std::remove_if(buffers.begin() + 1,
                       buffers.end(),
                       [](auto &b) { return b->isUntouchedScratch(); }),
        buffers.end());
    if (buffers.size() < 2) {
        statusMessage(FString{"no other buffer"});
        return;
    }
    const auto &root = _env->core().project().settings().root;
    auto names = std::vector<FString>{};
    auto width = size_t{20};
    for (auto &buffer : buffers) {
        auto name = FString{};
        auto *file = buffer->file();
        if (auto *view = dynamic_cast<UnsavableFile *>(file)) {
            name = FString{view->title(), Palette::comment};
        }
        else if (file) {
            auto path = file->path();
            if (auto relative = path.lexically_relative(root);
                !root.empty() && !relative.empty() &&
                *relative.begin() != "..") {
                path = relative;
            }
            name = FString{path.filename().string()};
            if (path.has_parent_path()) {
                name += FString{"  " + path.parent_path().string(),
                                Palette::comment};
            }
        }
        else {
            name = FString{"[unnamed]", Palette::comment};
        }
        if (buffer->isChanged()) {
            name += FString{" *"};
        }
        width = std::max(width, textColumns(name) + 3);
        names.push_back(std::move(name));
    }
    auto switcher = std::make_shared<BufferSwitcher>(buffers, std::move(names));
    switcher->move(step);
    auto popup = std::make_shared<Popup>(this, FString{"Buffers"});
    popup->content(switcher);
    popup->maxSize(std::min<size_t>(width + 2, 100), switcher->rows() + 2);
    auto weakPopup = std::weak_ptr{popup};
    switcher->onChoose([this, weakPopup](std::shared_ptr<Buffer> buffer) {
        finishSwitch(buffer);
        if (auto popup = weakPopup.lock()) {
            popup->close();
        }
    });
    switcher->onActivity([this] { restartSwitchTimer(); });
    _bufferSwitcher = switcher;
    showPopup(popup);
    restartSwitchTimer();
}

void MainWindow::restartSwitchTimer() {
    auto &timer = _env->core().context().timer();
    timer.cancel(_switchTimer);
    // A terminal cannot tell when Ctrl is let go: the choice is taken when
    // no switch key came for a moment. A newer key restarts it, and a task
    // an older timer queued meanwhile is stale.
    const auto generation = ++_switchGeneration;
    auto taken = [alive = std::weak_ptr{_alive}, generation, this] {
        if (alive.expired() || generation != _switchGeneration) {
            return;
        }
        _switchTimer = 0;
        if (auto switcher = _bufferSwitcher.lock()) {
            finishSwitch(switcher->chosen());
            if (_popup) {
                _popup->close();
            }
            if (dropClosedPopup()) {
                triggerRedraw();
            }
        }
    };
    _switchTimer = timer.setTimeout(
        _switchDelay,
        [gui = &_env->context().guiQueue(), taken] { gui->addTask(taken); });
}

void MainWindow::finishSwitch(std::shared_ptr<Buffer> buffer) {
    _env->core().context().timer().cancel(_switchTimer);
    ++_switchGeneration; // A timer's task still queued is stale now.
    _switchTimer = 0;
    _bufferSwitcher.reset();
    auto *editor = currentEditor();
    if (!buffer || !editor) {
        return;
    }
    // Still open (it may have been closed meanwhile)?
    auto &buffers = _env->core().files().buffers();
    if (std::find(buffers.begin(), buffers.end(), buffer) == buffers.end()) {
        return;
    }
    editor->buffer(buffer);
    updateTitle();
    _jumpList.updatePosition(editor->shared_from_this());
    triggerRedraw();
}

namespace {

/// The annotations worth going through (errors, warnings, notes; not
/// breakpoints), sorted by line.
std::vector<const Diagnostics::Diagnostic *> problems(Buffer &buffer) {
    auto ret = std::vector<const Diagnostics::Diagnostic *>{};
    for (auto &diagnostic : buffer.diagnostics().list()) {
        if (annotationKind(diagnostic).messageAtEnd) {
            ret.push_back(&diagnostic);
        }
    }
    std::stable_sort(ret.begin(), ret.end(), [](auto *a, auto *b) {
        return a->range.begin.y() < b->range.begin.y();
    });
    return ret;
}

} // namespace

void MainWindow::showAnnotations() {
    _nextKind = NextKind::Annotations; // F8 goes through these now.
    struct Place {
        std::filesystem::path path;
        Position position;
    };
    auto places = std::make_shared<std::vector<Place>>();
    auto items = std::vector<QuickListItem>{};
    const auto &root = _env->core().project().settings().root;
    auto add = [&](Buffer &buffer) {
        auto *file = buffer.file();
        if (!file || isConsoleBuffer(buffer)) {
            return;
        }
        auto name = file->path();
        if (auto relative = name.lexically_relative(root);
            !root.empty() && !relative.empty() && *relative.begin() != "..") {
            name = relative;
        }
        for (auto *diagnostic : problems(buffer)) {
            const auto &kind = annotationKind(*diagnostic);
            auto text = FString{kind.sign + " ", kind.signFormat};
            text += FString{diagnostic->message};
            const auto where = name.string() + ":" +
                               std::to_string(diagnostic->range.begin.y() + 1);
            items.push_back({
                .text = std::move(text),
                .value = std::to_string(places->size()),
                .emphasisStart = 0,
                .hint = FString{where, Palette::comment},
            });
            places->push_back({file->path(), diagnostic->range.begin});
        }
    };
    // The current file first.
    auto *current = currentEditor();
    if (current) {
        add(current->buffer());
    }
    for (auto &buffer : _env->core().files().buffers()) {
        if (!current || buffer.get() != &current->buffer()) {
            add(*buffer);
        }
    }
    if (items.empty()) {
        statusMessage(FString{"no errors, warnings or notes"});
        return;
    }
    showChoice(
        FString{"Annotations"},
        [items] { return items; },
        [this, places](std::string value) {
            auto &place = places->at(std::stoul(value));
            open(place.path,
                 static_cast<int>(place.position.x()),
                 static_cast<int>(place.position.y()));
        });
}

namespace {

constexpr auto bookmarkSource = "bookmark";

void registerBookmarkKind() {
    static const auto done = [] {
        auto kind = AnnotationKind{};
        kind.sign = "◆";
        kind.asciiSign = "*";
        kind.signFormat = Palette::signBreakpoint;
        kind.priority = 35; // Below breakpoints, above errors
        registerAnnotationKind(bookmarkSource, kind);
        return true;
    }();
    (void)done;
}

/// The lines with bookmarks in `buffer`, sorted.
std::vector<size_t> bookmarkLines(Buffer &buffer) {
    auto ret = std::vector<size_t>{};
    for (auto &d : buffer.diagnostics().list()) {
        if (d.source == bookmarkSource) {
            ret.push_back(static_cast<size_t>(d.range.begin.y()));
        }
    }
    std::sort(ret.begin(), ret.end());
    return ret;
}

} // namespace

void MainWindow::toggleBookmark() {
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    registerBookmarkKind();
    auto &diagnostics = editor->buffer().diagnostics();
    const auto line = editor->cursor().y();
    auto lines = bookmarkLines(editor->buffer());
    auto it = std::find(lines.begin(), lines.end(), line);
    if (it != lines.end()) {
        lines.erase(it);
    }
    else {
        lines.push_back(line);
    }
    auto marks = std::vector<Diagnostics::Diagnostic>{};
    for (auto l : lines) {
        marks.push_back({
            .type = DiagnosticType::Note,
            .source = bookmarkSource,
            .message = {},
            .range = {{0, l}, {0, l}},
        });
    }
    diagnostics.publish(bookmarkSource, std::move(marks));
    triggerRedraw();
}

void MainWindow::gotoBookmark(int step) {
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    const auto lines = bookmarkLines(editor->buffer());
    if (lines.empty()) {
        statusMessage(FString{"no bookmarks in this file (Alt+B sets one)"});
        return;
    }
    const auto line = editor->cursor().y();
    auto target = step > 0 ? lines.front() : lines.back(); // Around the ends
    if (step > 0) {
        for (auto l : lines) {
            if (l > line) {
                target = l;
                break;
            }
        }
    }
    else {
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
            if (*it < line) {
                target = *it;
                break;
            }
        }
    }
    editor->cursor(Cursor{editor->buffer(), 0, target});
    editor->fitCursor();
    _jumpList.updatePosition(editor->shared_from_this());
    triggerRedraw();
}

void MainWindow::gotoAnnotation(int step) {
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    const auto list = problems(editor->buffer());
    if (list.empty()) {
        statusMessage(FString{"no errors, warnings or notes in this file"});
        return;
    }
    const auto line = editor->cursor().y();
    const Diagnostics::Diagnostic *target = nullptr;
    if (step > 0) {
        for (auto *d : list) {
            if (static_cast<size_t>(d->range.begin.y()) > line) {
                target = d;
                break;
            }
        }
        if (!target) {
            target = list.front(); // Around the end.
        }
    }
    else {
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            if (static_cast<size_t>((*it)->range.begin.y()) < line) {
                target = *it;
                break;
            }
        }
        if (!target) {
            target = list.back();
        }
    }
    editor->cursor(Cursor{editor->buffer(), target->range.begin});
    editor->fitCursor();
    _jumpList.updatePosition(editor->shared_from_this());
    triggerRedraw();
}

namespace {

constexpr auto searchSource = "search";
constexpr auto currentSearchSource = "search-current";

/// The kinds of the find bar's matches: a background over the text, no
/// sign, below every other annotation.
void registerSearchKinds() {
    static const auto done = [] {
        auto match = AnnotationKind{};
        match.rangeFormat = Palette::searchMatch;
        match.priority = -20;
        registerAnnotationKind(searchSource, match);
        auto current = match;
        current.rangeFormat = Palette::searchCurrent;
        current.priority = -10;
        registerAnnotationKind(currentSearchSource, current);
        return true;
    }();
    (void)done;
}

/// `matches` as annotations of `buffer`, `current` (an index, or past the
/// end for none) in its own color.
void showMatches(Buffer &buffer,
                 const std::vector<SearchMatch> &matches,
                 size_t current) {
    registerSearchKinds();
    auto all = std::vector<Diagnostics::Diagnostic>{};
    auto one = std::vector<Diagnostics::Diagnostic>{};
    for (size_t i = 0; i < matches.size(); ++i) {
        auto &m = matches[i];
        auto diagnostic = Diagnostics::Diagnostic{
            .type = DiagnosticType::Note,
            .source = i == current ? currentSearchSource : searchSource,
            .message = {},
            .range = {{m.begin, m.line}, {m.end, m.line}},
        };
        (i == current ? one : all).push_back(std::move(diagnostic));
    }
    buffer.diagnostics().publish(searchSource, std::move(all));
    buffer.diagnostics().publish(currentSearchSource, std::move(one));
}

void clearMatches(Buffer &buffer) {
    buffer.diagnostics().clearSource(searchSource);
    buffer.diagnostics().clearSource(currentSearchSource);
}

/// The first match at or after `position` (step 1), or the last one before
/// it (step -1), around the ends; matches.size() if there are none.
size_t matchFrom(const std::vector<SearchMatch> &matches,
                 Position position,
                 int step,
                 bool atToo) {
    if (matches.empty()) {
        return 0;
    }
    auto before = [&](const SearchMatch &m) {
        return m.line < position.y() ||
               (m.line == position.y() && m.begin < position.x());
    };
    if (step > 0) {
        for (size_t i = 0; i < matches.size(); ++i) {
            const auto at = matches[i].line == position.y() &&
                            matches[i].begin == position.x();
            if (!before(matches[i]) && (atToo || !at)) {
                return i;
            }
        }
        return 0;
    }
    for (size_t i = matches.size(); i-- > 0;) {
        if (before(matches[i])) {
            return i;
        }
    }
    return matches.size() - 1;
}

} // namespace

void MainWindow::showVimSearch(int direction) {
    _vimSearch = direction;
    showFindBar(false);
    _vimSearch = 0;
}

void MainWindow::showFindBar(bool replace) {
    const auto vimDirection = _vimSearch;
    auto *target = currentEditor();
    if (!target) {
        return;
    }
    // Replace in a results view: in the files of its results.
    if (replace) {
        if (auto *results = resultsFile(target->buffer())) {
            showReplaceResults(*results);
            return;
        }
    }
    // A selection on one line is the query.
    // As find in project: the selection, else the word the cursor is on,
    // else the last search.
    auto query = _lastQuery;
    if (auto selection = target->selection();
        !selection.empty() && selection.begin().y() == selection.end().y() &&
        !vimDirection) {
        query = toString(selection);
    }
    else if (auto word = wordUnderCursor(*target);
             !word.empty() && !vimDirection) {
        query = std::move(word);
    }
    if (vimDirection) {
        query.clear(); // As vim's /: earlier ones with Alt+Up.
    }
    auto bar = std::make_shared<FindBar>(query, _lastOptions);
    bar->history(_searchHistory);
    auto popup = std::make_shared<Popup>(this,
                                         FString{vimDirection > 0   ? "/"
                                                 : vimDirection < 0 ? "?"
                                                 : replace          ? "Replace"
                                                                    : "Find"});
    popup->content(bar);
    popup->anchor(&target->bufferView());
    popup->maxSize(56, replace ? 4 : 3);
    if (replace) {
        bar->secondField("with", _lastReplacement);
    }

    struct State {
        std::vector<SearchMatch> matches;
        size_t current = 0;
        Position start;
        bool accepted = false; ///< vim's /: Enter, not Escape
    };
    auto state = std::make_shared<State>();
    state->start = target->cursor().pos();
    auto *raw = bar.get();
    auto show = [this, target, raw, state](bool moveCursor) {
        if (state->matches.empty()) {
            showMatches(target->buffer(), {}, 0);
            return;
        }
        showMatches(target->buffer(), state->matches, state->current);
        raw->status(FString{std::to_string(state->current + 1) + "/" +
                                std::to_string(state->matches.size()),
                            Palette::comment});
        if (moveCursor) {
            auto &m = state->matches.at(state->current);
            target->cursor(Cursor{target->buffer(), m.begin, m.line});
            target->fitCursor();
        }
        triggerRedraw();
    };
    auto search = [this, target, raw, state, show, vimDirection] {
        auto searcher = Searcher{raw->query(), raw->options()};
        state->matches.clear();
        if (!searcher.error().empty()) {
            raw->status(FString{searcher.error(), Palette::error});
            showMatches(target->buffer(), {}, 0);
            triggerRedraw();
            return;
        }
        state->matches = searcher.findAll(target->buffer().text());
        if (state->matches.empty()) {
            raw->status(FString{raw->query().empty() ? "" : "no matches",
                                Palette::comment});
            showMatches(target->buffer(), {}, 0);
            triggerRedraw();
            return;
        }
        // From where the search started, as it is typed; vim's / and ? from
        // the next match after it, or the one before.
        state->current =
            vimDirection
                ? matchFrom(state->matches, state->start, vimDirection, false)
                : matchFrom(state->matches, state->start, 1, true);
        show(true);
    };
    bar->onChange(search);
    bar->onStep([this, state, show](int step) {
        if (state->matches.empty()) {
            return;
        }
        const auto size = state->matches.size();
        const auto next = (state->current + size + step) % size;
        if ((step > 0 && next < state->current) ||
            (step < 0 && next > state->current)) {
            statusMessage(FString{"search wrapped around"});
        }
        state->current = next;
        show(true);
    });
    if (replace) {
        bar->onReplace([this, target, raw, state, search](bool all) {
            if (state->matches.empty() ||
                (target->file() && target->file()->isReadOnly())) {
                return;
            }
            _lastReplacement = raw->second();
            auto searcher = Searcher{raw->query(), raw->options()};
            auto &buffer = target->buffer();
            auto replaceAt = [&](const SearchMatch &m) {
                const auto line = std::string{buffer.lineAt(m.line)};
                const auto text = searcher.replacement(line, m, raw->second());
                ::replace(CursorRange{Cursor{buffer, m.begin, m.line},
                                      Cursor{buffer, m.end, m.line}},
                          text);
                return text;
            };
            if (all) {
                // From the end, so that the earlier positions stay right.
                const auto count = state->matches.size();
                for (auto it = state->matches.rbegin();
                     it != state->matches.rend();
                     ++it) {
                    replaceAt(*it);
                }
                statusMessage(FString{"replaced " + std::to_string(count)});
                state->start = target->cursor().pos();
            }
            else {
                const auto m = state->matches.at(state->current);
                const auto text = replaceAt(m);
                // On from after what it was replaced with.
                state->start = {m.begin + FString{text}.size(), m.line};
            }
            search();
        });
    }
    if (vimDirection) {
        auto weakPopup = std::weak_ptr{popup};
        bar->onEnter([this, target, raw, state, weakPopup, vimDirection] {
            if (state->matches.empty()) {
                return;
            }
            state->accepted = true;
            auto &vim = target->vimState();
            vim.lastSearch = raw->query();
            vim.lastSearchForward = vimDirection > 0;
            vim.lastSearchOptions = raw->options();
            _jumpList.updatePosition(target->shared_from_this());
            if (auto popup = weakPopup.lock()) {
                popup->close(); // Dropped after this key.
            }
        });
    }
    popup->onClose([this, target, raw, state, vimDirection] {
        if (vimDirection && !state->accepted) {
            // Escape: back to where the search started.
            target->cursor(Cursor{target->buffer(), state->start});
            target->fitCursor();
        }
        clearMatches(target->buffer());
        _lastQuery = raw->query();
        rememberQuery(_lastQuery);
        _lastOptions = raw->options();
        if (!_lastQuery.empty()) {
            _nextKind = NextKind::Matches;
        }
        triggerRedraw();
    });
    showPopup(popup);
    if (!query.empty()) {
        search();
    }
}

void MainWindow::rememberQuery(const std::string &query) {
    if (query.empty()) {
        return;
    }
    std::erase(_searchHistory, query);
    _searchHistory.push_back(query);
    constexpr size_t maxHistory = 50;
    if (_searchHistory.size() > maxHistory) {
        _searchHistory.erase(_searchHistory.begin());
    }
}

void MainWindow::showReplaceResults(ResultsFile &results) {
    const auto count = results.results().size();
    if (!count) {
        statusMessage(FString{"no results to replace"});
        return;
    }
    auto bar = std::make_shared<FindBar>(_lastReplacement);
    bar->showToggles(false);
    bar->status(FString{"Enter", Palette::comment});
    auto popup = std::make_shared<Popup>(
        this, FString{"Replace " + std::to_string(count) + " results with"});
    popup->content(bar);
    popup->maxSize(70, 3);
    auto *raw = bar.get();
    auto weakPopup = std::weak_ptr{popup};
    auto view = currentEditor()->buffer().weak_from_this();
    bar->onStep([this, raw, weakPopup, view](int) {
        _lastReplacement = raw->query();
        if (auto popup = weakPopup.lock()) {
            popup->close(); // Dropped after this key.
        }
        auto buffer = view.lock();
        auto *results = buffer ? resultsFile(*buffer) : nullptr;
        if (!results) {
            return;
        }
        const auto [replaced, files] =
            replaceResults(*_env, *results, _lastReplacement);
        statusMessage(FString{"replaced " + std::to_string(replaced) + " in " +
                              std::to_string(files) + " files"});
    });
    showPopup(popup);
}

void MainWindow::findNext(int step) {
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    if (_lastQuery.empty()) {
        showFindBar();
        return;
    }
    auto searcher = Searcher{_lastQuery, _lastOptions};
    const auto matches = searcher.findAll(editor->buffer().text());
    if (matches.empty()) {
        statusMessage(FString{"no matches for " + _lastQuery});
        return;
    }
    const auto index = matchFrom(matches, editor->cursor().pos(), step, false);
    auto &m = matches.at(index);
    editor->cursor(Cursor{editor->buffer(), m.begin, m.line});
    editor->fitCursor();
    _jumpList.updatePosition(editor->shared_from_this());
    statusMessage(FString{std::to_string(index + 1) + "/" +
                          std::to_string(matches.size()) + "  " + _lastQuery});
    triggerRedraw();
}

void MainWindow::next(int step) {
    switch (_nextKind) {
    case NextKind::Matches:
        findNext(step);
        break;
    case NextKind::Results:
        gotoResult(step);
        break;
    case NextKind::Annotations:
        gotoAnnotation(step);
        break;
    }
}

void MainWindow::showFindInProject() {
    // The selection, else the word the cursor is on (as viw selects it),
    // else the last search.
    auto query = _lastQuery;
    if (auto *editor = currentEditor(); editor && _inputFocus == editor) {
        if (auto selection = editor->selection();
            !selection.empty() &&
            selection.begin().y() == selection.end().y()) {
            query = toString(selection);
        }
        else if (auto word = wordUnderCursor(*editor); !word.empty()) {
            query = std::move(word);
        }
    }
    auto bar = std::make_shared<FindBar>(query, _lastOptions);
    bar->history(_searchHistory);
    bar->secondField("files", _lastFiles);
    bar->status(FString{"Enter", Palette::comment});
    auto popup = std::make_shared<Popup>(this, FString{"Find in project"});
    popup->content(bar);
    popup->maxSize(80, 4);
    auto *raw = bar.get();
    auto weakPopup = std::weak_ptr{popup};
    bar->onStep([this, raw, weakPopup](int) {
        _lastQuery = raw->query();
        rememberQuery(_lastQuery);
        _lastOptions = raw->options();
        _lastFiles = raw->second();
        // Closed: dropped after this key (this function belongs to it).
        if (auto popup = weakPopup.lock()) {
            popup->close();
        }
        findInProject(_env,
                      ProjectSearch{_lastQuery, _lastOptions, _lastFiles});
    });
    showPopup(popup);
}

void MainWindow::openResultAt(ResultsFile &file, size_t index) {
    // Where it is now: it has followed edits if its file was open.
    const auto position = file.position(index);
    open(file.results().at(index).path,
         static_cast<int>(position.x()),
         static_cast<int>(position.y()));
    file.track(*_env); // Its file is open now: follow it from here.
}

bool MainWindow::openResult(Editor &view, size_t line) {
    auto *file = resultsFile(view.buffer());
    if (!file) {
        return false;
    }
    auto index = file->resultAt(line);
    if (!index) {
        return true; // A heading: nothing to open.
    }
    file->current = *index;
    _lastResults = view.buffer().weak_from_this();
    _nextKind = NextKind::Results;
    openResultAt(*file, *index);
    return true;
}

void MainWindow::findReferences() {
    for (auto &navigation : _env->core().plugins().get<INavigation>()) {
        if (navigation->findReferences(_env)) {
            _nextKind = NextKind::Results;
            return;
        }
    }
    // No language server: the word as a whole word, in the project.
    auto *editor = currentEditor();
    const auto word = editor ? wordUnderCursor(*editor) : std::string{};
    if (word.empty()) {
        statusMessage(FString{"find_references: no word at the cursor"});
        return;
    }
    statusMessage(FString{"no language server: finding the word " + word});
    auto options = SearchOptions{};
    options.matchCase = true;
    options.wholeWord = true;
    findInProject(_env, ProjectSearch{word, options, {}});
}

void MainWindow::gotoResult(int step) {
    auto buffer = _lastResults.lock();
    auto *file = buffer ? resultsFile(*buffer) : nullptr;
    if (!file || file->results().empty()) {
        statusMessage(FString{"no results"});
        return;
    }
    const auto size = file->results().size();
    auto index = file->current.value_or(step > 0 ? size - 1 : 0);
    index = (index + size +
             static_cast<size_t>(step % static_cast<int>(size) +
                                 static_cast<int>(size))) %
            size;
    file->current = index;
    auto &result = file->results().at(index);
    openResultAt(*file, index);
    statusMessage(FString{std::to_string(index + 1) + "/" +
                          std::to_string(size) + "  " +
                          result.path.filename().string()});
}

void MainWindow::askToRestart() {
    if (!mayRestart("restart_medit")) {
        return;
    }
    auto unsaved = std::vector<std::string>{};
    for (auto &buffer : _env->core().files().buffers()) {
        if (buffer->isChanged() && !buffer->isUntouchedScratch()) {
            unsaved.push_back(buffer->file()
                                  ? buffer->path().filename().string()
                                  : "[unnamed]");
        }
    }
    auto restart = [this] {
        restartMedit(_env->context(), medit::main::startArguments);
    };
    if (unsaved.empty()) {
        restart();
        return;
    }
    auto message = std::string{"Restart medit? Unsaved changes are lost in:"};
    for (size_t i = 0; i < unsaved.size() && i < 5; ++i) {
        message += "\n  " + unsaved.at(i);
    }
    if (unsaved.size() > 5) {
        message += "\n  and " + std::to_string(unsaved.size() - 5) + " more";
    }
    auto question = std::make_shared<Confirmation>(FString{message}, "restart");
    auto popup = std::make_shared<Popup>(this, FString{"Restart"});
    popup->content(question);
    popup->maxSize(70, question->rows() + 2);
    auto weak = std::weak_ptr{popup};
    question->onAnswer([weak, restart](bool yes) {
        if (auto popup = weak.lock()) {
            popup->close();
        }
        if (yes) {
            restart();
        }
    });
    showPopup(popup);
}

void MainWindow::showPopup(std::shared_ptr<Popup> popup) {
    if (_popup) {
        _popup->close();
    }
    _popup = std::move(popup);
    _popup->asciiFrame(_env->core().project().settings().signs == "ascii");
    placePopup();
    triggerRedraw();
}

bool MainWindow::dropClosedPopup() {
    if (_popup && _popup->isClosed()) {
        _popup.reset();
        return true;
    }
    return false;
}

void MainWindow::draw(IScreen &screen) {
    dropClosedPopup();
    if (_popup || _inputFocus == &_sidebar)
        screen.cursorStyle(CursorStyle::Block);
    else if (auto e = currentEditor())
        screen.cursorStyle(e->mode().cursorStyle());

    _sidebar.draw(screen);
    // A button in the leftmost editor's title row shows and hides the tree.
    const auto ascii = _env->core().project().settings().signs == "ascii";
    for (size_t i = 0; i < _editors.size(); ++i) {
        _editors[i]->headerButton(i != 0                 ? ""
                                  : _layout.sidebarWidth ? (ascii ? "<" : "◂")
                                                         : (ascii ? ">" : "▸"));
    }
    showOthers();
    for (auto &editor : _editors) {
        if (editor->height() > 0 && editor->width() >= 8)
            editor->draw(screen);
    }
    if (_layout.consoleRows > 0) {
        if (_console->height() > 0 && _console->width() >= 8)
            _console->draw(screen);
        drawConsoleBar(screen);
    }

    if (_inputFocus != &_sidebar)
        _completeView->draw(screen);

    drawInfo(screen);

    // Over the editor's text, below its title row.
    if (isWelcomeShown()) {
        auto *editor = currentEditor();
        const auto top = editor->bufferView().y();
        _welcome->x(editor->x());
        _welcome->y(top);
        _welcome->width(editor->width());
        _welcome->height(editor->y() + editor->height() > top
                             ? editor->y() + editor->height() - top
                             : 0);
        _welcome->draw(screen);
    }

    if (_popup) {
        _popup->draw(screen);
    }

    if (height() > 0 && width() > 0 && _options.statusLine) {
        auto &editor = _editors.at(_currentEditor);
        const auto modeName = std::string{editor->mode().name()};
        auto statusMessage = FString{
            " - " + (modeName == "human" ? "human mode" : modeName) + " - "};
        // For a while after human mode starts: how to get vim back.
        if (modeName == "human" &&
            std::chrono::steady_clock::now() < _humanHintUntil) {
            statusMessage += FString{"use switch vim mode to enable vim  ",
                                     Palette::comment};
        }
        // Until it is saved, also after the message is gone.
        if (auto problems = saveProblems(); !problems.empty()) {
            statusMessage += FString{problems, Palette::error};
            statusMessage += FString{"  "};
        }
        statusMessage += _statusMessage;
        // Without a message: what the cursor's line is annotated with.
        if (_statusMessage.empty()) {
            if (auto *annotation = topAnnotation(editor->buffer().diagnostics(),
                                                 editor->cursor().y());
                annotation && !annotation->message.empty()) {
                statusMessage +=
                    FString{annotation->message,
                            annotationKind(*annotation).signFormat};
            }
        }
        auto fill = FString{width(), FChar{" "}};
        _screen.draw(0, height() - 1, fill);
        _screen.draw(0, height() - 1, statusMessage.substr(0, width()));

        auto cur = editor->cursor();
        // Of fixed width as the cursor moves (the line as wide as the line
        // count, the column three wide), so what is left of it stays put.
        const auto lineCount = std::to_string(cur.buffer().lines().size());
        auto line = std::to_string(cur.y() + 1);
        auto column = std::to_string(cur.x() + 1);
        if (line.size() < lineCount.size()) {
            line.insert(0, lineCount.size() - line.size(), ' ');
        }
        if (column.size() < 3) {
            column.append(3 - column.size(), ' ');
        }
        auto cursorMessage = FString{line + "/" + lineCount + ", " + column};
        if (auto build = buildStatus(); !build.empty()) {
            cursorMessage = FString{build, Palette::comment} + FString{"  "} +
                            cursorMessage;
        }

        // Who changed the cursor's line, where there is room for it.
        if (_gitBlame) {
            if (auto blame = blameForLine(
                    _env, editor->buffer(), editor->cursor().y())) {
                const auto used = statusMessage.size() + cursorMessage.size();
                const auto room = width() > used + 6 ? width() - used - 6 : 0;
                if (auto text = fitStatusText(formatBlame(*blame), room)) {
                    cursorMessage = FString{*text, Palette::comment} +
                                    FString{"  "} + cursorMessage;
                }
            }
        }

        if (cursorMessage.size() < width())
            _screen.draw(width() - cursorMessage.size() - 1,
                         height() - 1,
                         cursorMessage);
    }
}

void MainWindow::updateCursor(IScreen &screen) const {
    if (width() == 0 || height() == 0)
        return;
    if (_popup && !_popup->isClosed()) {
        _popup->updateCursor(screen);
        return;
    }
    if (_inputFocus == &_sidebar) {
        _sidebar.updateCursor(screen);
        return;
    }
    const auto *view = dynamic_cast<const IView *>(_inputFocus);
    if (view && (view->width() < 8 || view->height() == 0)) {
        screen.cursor(0, 0);
        return;
    }
    _inputFocus->updateCursor(screen);
}

bool MainWindow::keyPress(std::shared_ptr<IEnvironment> env) {
    _closedEditor.reset(); // A split closed by the key before.
    if (_popup) {
        _popup->keyPress(env);
        if (dropClosedPopup()) {
            triggerRedraw();
        }
        return true; // Nothing behind a popup gets keys.
    }
    // The note at the cursor takes no keys: Escape hides it and still goes
    // on (it also leaves insert mode or closes the completion), a hover goes
    // with any key, also one asked for and not yet come
    auto hidNote = false;
    if (_info.kind != InfoKind::None || _info.pending != InfoKind::None) {
        hidNote = _info.kind != InfoKind::None;
        if (env->key() == KeyEvent{Key::Escape} ||
            _info.kind == InfoKind::Hover || _info.pending == InfoKind::Hover) {
            hideInfo();
        }
        else {
            hidNote = false;
        }
    }
    if (_resizingPanels) {
        const auto key = env->key();
        if (key == KeyEvent{Key::Left}) {
            resizePanels(-1, 0);
        }
        else if (key == KeyEvent{Key::Right}) {
            resizePanels(1, 0);
        }
        else if (key == KeyEvent{Key::Up}) {
            resizePanels(0, 1);
        }
        else if (key == KeyEvent{Key::Down}) {
            resizePanels(0, -1);
        }
        else if (key == KeyEvent{Key::Escape} ||
                 (key.key == Key::Text &&
                  (key.symbol == '\n' || key.symbol == '\r'))) {
            _resizingPanels = false;
            statusMessage(FString{""});
        }
        return true; // Other keys do nothing until it ends.
    }
    // Window-wide keys, whatever has the focus (the tree, the console, ...).
    if (env->key() == KeyEvent{Key::KeyCombination, 'T', Modifiers::Ctrl}) {
        showConsole();
        return true;
    }
    if (env->key() == KeyEvent{Key::KeyCombination, 'G', Modifiers::Ctrl}) {
        startResizingPanels();
        return true;
    }
    // The console's tabs, while it has the focus
    if (_env->showConsole() && _inputFocus == _console.get() &&
        (env->key() == KeyEvent{Key::PageDown, {}, Modifiers::Ctrl} ||
         env->key() == KeyEvent{Key::PageUp, {}, Modifiers::Ctrl})) {
        nextConsoleTab(env->key().key == Key::PageDown ? 1 : -1);
        triggerRedraw();
        return true;
    }
    const auto sidebarOrEditorFocused =
        _inputFocus == &_sidebar ||
        _inputFocus == _editors.at(_currentEditor).get();
    if (env->key() == KeyEvent{Key::F3} && sidebarOrEditorFocused) {
        toggleSidebar();
        return true;
    }
    if (env->key() == KeyEvent{Key::F6} && sidebarOrEditorFocused) {
        if (_inputFocus == &_sidebar) {
            resetFocus();
        }
        else {
            focusSidebar();
        }
        return true;
    }
    if (_inputFocus == &_sidebar) {
        if (env->key() == KeyEvent{Key::Escape})
            resetFocus();
        else if (env->key() ==
                 KeyEvent{Key::KeyCombination, 'P', Modifiers::Ctrl})
            showCommandPalette(); // Does nothing without Options::palette
        else if (env->key() == KeyEvent{Key::Delete})
            askToRemoveFile();
        else
            _sidebar.keyPress(env);
        return true; // Never pass tool input to an editor.
    }
    if (_inputFocus == currentEditor() && _completeView->visible()) {
        if (_completeView->keyPress(env)) {
            if (currentEditor()) {
                env->core().files().updateHighlighting();
            }
            return true; // Otherwise give key events to editor
        }
    }

    /// In practice only check if the key if return or escape
    if (_interactions.keyPress(env)) {
        return true;
    }

    // Enter in a results view opens the result (F2 too).
    if (auto *editor = currentEditor();
        editor && _inputFocus == editor && env->key().key == Key::Text &&
        env->key().symbol == '\n' && resultsFile(editor->buffer()) &&
        openResult(*editor, editor->cursor().y())) {
        return true;
    }

    // Escape with nothing to cancel (vim's normal mode with nothing
    // pending, or human mode without a selection) hides the console and goes
    // back to the editor. Not the Escape that leaves insert or visual mode.
    auto escapes = false;
    if (env->key() == KeyEvent{Key::Escape} && !hidNote) {
        if (auto *editor = dynamic_cast<Editor *>(_inputFocus)) {
            const auto mode = editor->mode().name();
            escapes = (mode == "normal" &&
                       editor->vimState().parser.pending().empty()) ||
                      (mode == "human" && !editor->selectionAnchor());
        }
    }

    if (_inputFocus->keyPress(env)) {
        if (auto e = currentEditor()) {
            env->core().files().updateHighlighting();
            _jumpList.updatePosition(e->shared_from_this());
            completeOnTrigger(env->key());
            signatureOnTyping(env->key());
        }
        scheduleAutosave();
        if (escapes) {
            escape();
        }
        return true;
    }
    if (escapes) {
        escape();
        return true;
    }

    return false;
}

void MainWindow::updateLocatorBuffer() {
    _env->core().project().refresh();
}

void MainWindow::updateSidebarFiles() {
    auto &project = _env->core().project();
    _sidebar.title(sidebarTitle(project.sourceKind()));
    // ± switches the tree between the project's files and the changes.
    _sidebar.titleButton("±", project.showsChanges(), [this] {
        StandardCommands::get()
            .namedCommands.at("filetree_show_changes")
            .f(_env);
        updateSidebarFiles();
        triggerRedraw();
    });
    _sidebar.files(project.settings().root,
                   project.files(),
                   project.projectFiles().status);
}

void MainWindow::openProjectFile(const std::filesystem::path &path) {
    // Listing the changed files is for reviewing changes: show the diff,
    // which also works for a deleted file.
    auto &project = _env->core().project();
    if (project.sourceKind() == FileSourceKind::Changed &&
        project.projectFiles().status.contains(path)) {
        showGitDiff(_env, path);
        updateTitle();
        return;
    }
    open(path);
}

bool MainWindow::open(std::filesystem::path path,
                      std::optional<int> x,
                      std::optional<int> y) {
    if (!path.empty() && _options.ownDocument && path != _ownDocument &&
        _onOpenElsewhere) {
        return _onOpenElsewhere(path, x.value_or(0), y.value_or(0));
    }
    if (path.empty() || !mayUse(path, "open")) {
        return false;
    }

    auto editor = currentEditor();
    if (!editor) {
        return false;
    }

    // A buffer open with this path: also a view without a file on disk,
    // such as a diff ("tmp:/..."), or a file deleted since it was opened.
    auto buffer = std::shared_ptr<Buffer>{};
    for (auto &open : _env->core().files().buffers()) {
        if (open->path() == path) {
            // Open already, perhaps by another user: only if this window may
            // see it too.
            auto &fileSystem = this->fileSystem();
            if (!open->file() || &fileSystem == &_env->core().fileSystem() ||
                dynamic_cast<UnsavableFile *>(open->file()) ||
                fileSystem.stat(open->path()).exists) {
                buffer = open;
            }
            else {
                return false;
            }
            break;
        }
    }

    if (!buffer) {
        path = std::filesystem::absolute(path);
        auto &fileSystem = this->fileSystem();
        const auto info = fileSystem.stat(path);
        if (!info.exists || info.isDirectory) {
            statusMessage(
                FString{"trying to open non existing path " + path.string()});
            return false;
        }
        buffer = _env->core().files().open(path, &fileSystem);
        if (!buffer) {
            return false;
        }
    }

    // The empty buffer medit started with goes away when a file opens: it
    // is not worth keeping, or asking about.
    auto previous = editor->buffer().shared_from_this();
    editor->buffer(buffer);
    if (previous != buffer && previous->isUntouchedScratch()) {
        const auto shown = std::any_of(
            _editors.begin(), _editors.end(), [&](const auto &other) {
                return &other->buffer() == previous.get();
            });
        if (!shown) {
            _env->core().files().close(previous);
        }
    }

    {
        auto cur = editor->cursor();
        if (x) {
            cur.x(*x);
        }
        if (y) {
            cur.y(*y);
        }
        editor->cursor(cur);
    }

    _env->core().files().updateHighlighting();

    // Do a basic (and fast) highlighting before the lsp highligting kicks in
    BasicHighlighting::highlightStatic(editor->buffer());

    updateTitle();

    _jumpList.updatePosition(editor->shared_from_this());
    return true;
}

Editor *MainWindow::currentEditor() {
    if (_popup && !_popup->isClosed()) {
        if (auto editor = _popup->currentEditor()) {
            return editor; // A text field in the popup.
        }
    }
    if (_locator->visible()) {
        return _locator.get();
    }
    if (_commandPalette->visible()) {
        return _commandPalette.get();
    }
    if (_env->showConsole() && _inputFocus == _console.get()) {
        return _console.get();
    }
    if (_currentEditor >= _editors.size()) {
        _currentEditor = _editors.size() - 1;
    }
    return _editors.at(_currentEditor).get();

    throw std::runtime_error("could not get the right editor");
}

void MainWindow::resetFocus() {
    _inputFocus = _editors.at(_currentEditor).get();
}

void MainWindow::switchEditor() {
    _currentEditor = (_currentEditor + 1) % _editors.size();
    _inputFocus = currentEditor();
}

void MainWindow::paste(std::string text) {
    if (_popup || _inputFocus == &_sidebar)
        return;
    if (auto e = currentEditor()) {
        _env->standardCommands().normal_mode(env().shared_from_this());
        e->selection(replace(e->selection(), text));
        e->clearSelection();
        scheduleAutosave();
    }
}

bool MainWindow::mouseDown(int x, int y) {
    _drag = Drag::None;
    if (_popup) {
        if (_popup->isInside(x, y)) {
            _popup->mouseDown(x, y);
        }
        return true; // Nothing behind a popup gets clicks.
    }
    if (isWelcomeShown() && _welcome->isButton(x, y)) {
        switchVimMode();
        triggerRedraw();
        return true;
    }
    if (_layout.consoleRows > 0 &&
        y == static_cast<int>(_layout.editorHeight)) {
        // The tabs are on the line above the console; elsewhere on it a
        // drag resizes.
        for (auto &[first, end, index] : _consoleTabSpans) {
            if (x >= static_cast<int>(first) && x < static_cast<int>(end)) {
                showConsoleTab(_consoleTabs.at(index).name);
                triggerRedraw();
                return true;
            }
        }
        _drag = Drag::Console;
        return true;
    }
    if (_sidebar.visible() && x >= 0 && y >= 0 &&
        static_cast<size_t>(x) < _sidebar.width() &&
        static_cast<size_t>(y) < _sidebar.height()) {
        if (_sidebar.contains(x, y)) {
            // Focus first: opening a file moves focus back to the editor.
            _inputFocus = &_sidebar;
            _sidebar.mouseDown(x, y);
        }
        else {
            _sidebar.dividerClicked(y);
            _drag = Drag::Sidebar;
            _dragStartX = x;
            triggerRedraw();
        }
        return true; // The divider must not fall through to an editor.
    }
    // The title row's button (see draw): the tree.
    if (auto &first = *_editors.front();
        !first.headerButton().empty() && first.hasHeader() &&
        y == static_cast<int>(first.y()) && x == static_cast<int>(first.x())) {
        toggleSidebar();
        triggerRedraw();
        return true;
    }
    for (size_t i = 0; i < _editors.size(); ++i) {
        auto &e = *_editors.at(i);
        // The sign column, left of the line numbers: a breakpoint.
        const auto &view = e.bufferView();
        const auto inSigns = view.showLines() &&
                             x == static_cast<int>(view.x()) &&
                             y >= static_cast<int>(view.y()) &&
                             y < static_cast<int>(view.y() + view.height());
        // A click drops a selection (vim's visual mode ends); a drag from
        // the text makes a new one (see mouseMove).
        const auto inText = !inSigns && x >= static_cast<int>(view.x()) &&
                            y >= static_cast<int>(view.y()) &&
                            y < static_cast<int>(view.y() + view.height());
        if (e.isInside(x, y) && inText) {
            if (e.mode().name().starts_with("visual")) {
                e.mode(createNormalMode(e.isHuman()));
            }
            else {
                e.clearSelection();
            }
        }
        if (e.mouseDown(x, y)) {
            _currentEditor = i;
            _inputFocus = &e;
            if (inSigns) {
                StandardCommands::get()
                    .namedCommands.at("debug_toggle_breakpoint")
                    .f(_env);
            }
            else if (inText) {
                _drag = Drag::Editor;
                _dragEditor = i;
                _dragFrom = e.cursor().pos();
                _dragSelecting = false;
            }
            return true;
        }
    }
    if (_env->showConsole() && _console->mouseDown(x, y)) {
        _inputFocus = _console.get();
        // A compiler's "src/main.cpp:120:5: error": to the file there.
        openConsoleLocation();
        triggerRedraw();
        return true;
    }
    return false;
}

bool MainWindow::openConsoleLocation() {
    const auto cursor = _console->cursor();
    auto &buffer = _console->buffer();
    if (cursor.y() >= buffer.lines().size()) {
        return false;
    }
    // The cursor's character as a byte in the line (UTF-8).
    const auto &line = buffer.lineAt(cursor.y());
    auto text = std::string{};
    auto byte = size_t{0};
    for (size_t i = 0; i < line.size(); ++i) {
        if (i == cursor.x()) {
            byte = text.size();
        }
        text += std::string{std::string_view{line.at(i).c}};
    }
    if (cursor.x() >= line.size()) {
        return false;
    }
    auto where = fileLocationAt(text, byte);
    if (!where) {
        return false;
    }
    // As it is written, or from the project's root or medit's working
    // directory (where builds often print paths from).
    auto path = std::filesystem::path{where->text};
    auto candidates = std::vector<std::filesystem::path>{path};
    if (path.is_relative()) {
        candidates = {_env->core().project().settings().root / path,
                      std::filesystem::current_path() / path};
    }
    for (auto &candidate : candidates) {
        auto error = std::error_code{};
        if (std::filesystem::is_regular_file(candidate, error)) {
            open(candidate.lexically_normal(),
                 static_cast<int>(where->column.value_or(1) - 1),
                 static_cast<int>(*where->line - 1));
            _inputFocus = currentEditor();
            return true;
        }
    }
    return false;
}

void MainWindow::mouseWheel(int x, int y, int steps, int exactLines) {
    if (_popup) {
        // A list in the popup: its selection moves, one row a step.
        const auto saved = _env->key();
        for (int i = 0; i < std::abs(steps); ++i) {
            _env->key(KeyEvent{steps > 0 ? Key::Up : Key::Down});
            _popup->keyPress(_env);
        }
        _env->key(saved);
        triggerRedraw();
        return;
    }
    const auto &settings = _env->core().project().settings();
    const auto lines =
        exactLines ? exactLines
                   : steps * static_cast<int>(
                                 settings.wheelLines ? settings.wheelLines : 3);
    if (_sidebar.visible() && _sidebar.contains(x, y)) {
        _sidebar.scrollLines(lines);
        triggerRedraw();
        return;
    }
    for (auto &editor : _editors) {
        if (editor->isInside(x, y)) {
            editor->scrollLines(lines);
            triggerRedraw();
            return;
        }
    }
    if (_env->showConsole() && _console->isInside(x, y)) {
        _console->scrollLines(lines);
        triggerRedraw();
    }
}

bool MainWindow::mouseMove(int x, int y) {
    switch (_drag) {
    case Drag::None:
        return false;
    case Drag::Sidebar:
        if (x != _dragStartX) {
            // The divider follows the mouse; once moved sideways, the drag
            // resizes (and no longer scrolls).
            _dragStartX = -1;
            resizePanels(
                std::max(x, 0) + 1 - static_cast<int>(_layout.sidebarWidth), 0);
        }
        else {
            _sidebar.dividerClicked(y);
            triggerRedraw();
        }
        return true;
    case Drag::Console:
        // The separator follows the mouse.
        resizePanels(0, static_cast<int>(_layout.editorHeight) - y);
        return true;
    case Drag::Editor:
        return dragSelect(x, y);
    }
    return false;
}

bool MainWindow::dragSelect(int x, int y) {
    if (_dragEditor >= _editors.size()) {
        return false;
    }
    auto &editor = *_editors.at(_dragEditor);
    auto &view = editor.bufferView();
    if (view.width() == 0 || view.height() == 0) {
        return true;
    }
    // Within the text, also when the mouse leaves it.
    const auto column =
        std::clamp(x,
                   static_cast<int>(view.x()),
                   static_cast<int>(view.x() + view.width()) - 1);
    const auto row = std::clamp(y,
                                static_cast<int>(view.y()),
                                static_cast<int>(view.y() + view.height()) - 1);
    const auto to = fix(view.cursorFromScreenPosition(
        Position{static_cast<size_t>(column), static_cast<size_t>(row)}));
    if (!_dragSelecting) {
        if (to.pos() == _dragFrom) {
            return true; // Still on the first character: a click.
        }
        _dragSelecting = true;
        editor.cursor(Cursor{editor.buffer(), _dragFrom});
        if (editor.mode().name() == "normal") {
            editor.mode(vim::createVimVisualMode(false)); // Anchored here
        }
        else {
            editor.selectionAnchor(Cursor{editor.buffer(), _dragFrom});
        }
    }
    editor.cursor(to, false);
    triggerRedraw();
    return true;
}

bool MainWindow::mouseUp(int, int) {
    const auto wasDragging = _drag != Drag::None;
    _drag = Drag::None;
    return wasDragging;
}

void MainWindow::startResizingPanels() {
    _resizingPanels = true;
    statusMessage(FString{
        "Resize panels: arrows change the tree and the console, Enter or "
        "Escape when done"});
}

void MainWindow::resizePanels(int sidebarColumns, int consoleRows) {
    if (sidebarColumns && _layout.sidebarWidth > 0) {
        const auto wanted =
            static_cast<int>(_layout.sidebarWidth) + sidebarColumns;
        _sidebarWidth = static_cast<size_t>(std::max(
            wanted, static_cast<int>(MainWindowLayout::minimumSidebarWidth)));
    }
    if (consoleRows && _layout.consoleRows > 0) {
        // The layout shows `_split - 1` rows (see MainWindowLayout).
        const auto wanted = static_cast<int>(_layout.consoleRows) + consoleRows;
        _split = static_cast<size_t>(std::max(wanted, 1)) + 1;
    }
    resize();
    // Kept within the window: what the layout allowed is the new preference,
    // so that growing again starts from what is shown.
    if (_layout.sidebarWidth > 0) {
        _sidebarWidth = _layout.sidebarWidth;
    }
    if (_layout.consoleRows > 0) {
        _split = _layout.consoleRows + 1;
    }
    triggerRedraw();
}

void MainWindow::copy(bool shouldCut) {
    if (auto e = currentEditor()) {
        auto text = content(e->selection());
        if (shouldCut) {
            erase(e->selection());
            // TODO: selection clearing should be handled by erase
            e->clearSelection();
        }

        _screen.clipboardData(text);
        if (shouldCut) {
            _env->statusMessage({"cut to clipboard"});
        }
        else {
            _env->statusMessage({"copied to clipboard"});
        }
        return;
    }
    _screen.clipboardData("");
    _env->statusMessage({"failed to copy to clipboard"});
}

void MainWindow::triggerRedraw() {
    if (!_shouldRedraw) {
        _shouldRedraw = true;
        _env->context().guiQueue().addTask([] {}); // Automatically redraws
    }
}

void MainWindow::refreshScreen() {
    if (_shouldRedraw) {
        _shouldRedraw = false;

        {
            constexpr auto debug = true;
            if (debug) {
                if (auto e = currentEditor()) {
                    auto cursor = e->cursor();
                    _screen.draw(1,
                                 height() - 1,
                                 FString{std::to_string(cursor.y() + 1) + ", " +
                                         std::to_string(cursor.x() + 1)});
                }
            }
        }

        updateTitle();
        _screen.clear();
        draw(_screen);
        updateCursor(_screen);
        _screen.refresh();
    }
}

void MainWindow::updateTitle() {
    // The editor being worked in, not a popup's text field.
    if (_currentEditor >= _editors.size()) {
        return;
    }
    auto *editor = _editors.at(_currentEditor).get();

    if (auto file = editor->file()) {
        auto path = file->path();
        if (!path.empty() && *path.begin() == "tmp:") {
            // Do nothing
        }
        else if (path.has_parent_path()) {
            path = std::filesystem::relative(
                file->path(), _env->core().project().settings().root);
        }
        auto title = path.string() + " - medit";
        if (editor->buffer().isChanged()) {
            title += "*";
        }
        if (editor->buffer().diskState() != DiskState::InSync) {
            title += " [conflict]";
        }
        _screen.title(title);
    }
    else {
        _screen.title("[unnamed buffer]*");
    }
}

void MainWindow::statusMessage(FStringView str) {
    using namespace std::chrono_literals;
    _statusMessage = FString{str};

    auto &timer = _env->core().context().timer();
    timer.cancel(_statusTimerHandle);

    // On the GUI thread, and only if the window is still there (a user of a
    // shared session may have quit within the five seconds)
    _statusTimerHandle = timer.setTimeout(5s,
                                          [gui = &_env->context().guiQueue(),
                                           alive = std::weak_ptr{_alive},
                                           this] {
                                              gui->addTask([alive, this] {
                                                  if (!alive.expired()) {
                                                      _statusMessage = {};
                                                      triggerRedraw();
                                                  }
                                              });
                                          });

    triggerRedraw();
}

void MainWindow::escape() {
    _env->showConsole(false);
    _inputFocus = currentEditor();
    // With human keys only: there an Escape with nothing to cancel is meant.
    // In vim's normal mode Escape is pressed all the time; vim leaves with
    // quit instead (onQuit).
    if (_onEscape && _human) {
        _onEscape();
    }
}

void MainWindow::createConsoleTabs() {
    auto add = [this](std::string name,
                      std::string label,
                      std::vector<std::string_view> channels,
                      bool always) {
        auto tab = ConsoleTab{.name = std::move(name),
                              .label = std::move(label),
                              .always = always};
        for (auto channel : channels) {
            tab.channels.emplace_back(channel);
        }
        tab.buffer = _env->core().files().create();
        tab.buffer->assignFile(std::make_unique<UnsavableFile>(tab.label));
        _consoleTabs.push_back(std::move(tab));
    };
    // docs/console-tabs-design.md
    add("build", "Build", {Channel::build}, true);
    add("application", "Application", {}, false);
    add("medit", "medit", {Channel::editor, Channel::out, Channel::err}, true);
    add("lsp", "LSP", {Channel::lsp}, false);
    add("git", "Git", {Channel::git}, false);
    add("debugger", "Debugger", {Channel::debugger}, false);
    add("server", "Server", {Channel::server}, false);
    _currentConsoleTab = 0;
    _console->buffer(_consoleTabs.front().buffer);
}

MainWindow::ConsoleTab *MainWindow::consoleTab(std::string_view name) {
    for (auto &tab : _consoleTabs) {
        if (tab.name == name) {
            return &tab;
        }
    }
    return nullptr;
}

bool MainWindow::isConsoleBuffer(const Buffer &buffer) const {
    for (auto &tab : _consoleTabs) {
        if (tab.buffer.get() == &buffer) {
            return true;
        }
    }
    return &buffer == &_console->buffer();
}

Buffer &MainWindow::consoleBuffer(std::string_view name) {
    auto *tab = consoleTab(name);
    return tab ? *tab->buffer : _console->buffer();
}

void MainWindow::showConsoleTab(std::string_view name) {
    for (size_t i = 0; i < _consoleTabs.size(); ++i) {
        auto &tab = _consoleTabs.at(i);
        if (tab.name != name) {
            continue;
        }
        tab.used = true;
        tab.unread = false;
        tab.error = false;
        if (i != _currentConsoleTab) {
            _currentConsoleTab = i;
            _console->buffer(tab.buffer);
            _console->cursor(
                Cursor{*tab.buffer, 0, tab.buffer->lines().size() - 1});
        }
        return;
    }
}

void MainWindow::nextConsoleTab(int direction) {
    const auto count = _consoleTabs.size();
    for (size_t step = 1; step < count; ++step) {
        const auto index =
            (_currentConsoleTab + count +
             static_cast<size_t>(direction > 0 ? step : count - step)) %
            count;
        auto &tab = _consoleTabs.at(index);
        if (tab.always || tab.used) {
            showConsoleTab(tab.name);
            return;
        }
    }
}

void MainWindow::consoleWrite(std::string_view name, FString line) {
    auto *tab = consoleTab(name);
    if (!tab) {
        tab = consoleTab("medit");
    }
    const auto isError =
        !line.empty() && line.front().f == static_cast<int>(Palette::error);
    tab->used = true;
    tab->buffer->pushBack(std::move(line));
    if (tab == &_consoleTabs.at(_currentConsoleTab)) {
        _console->cursor(
            Cursor{*tab->buffer, 0, tab->buffer->lines().size() - 1});
    }
    else {
        tab->unread = true;
        tab->error = tab->error || isError;
    }
    triggerRedraw();
}

void MainWindow::logMessage(const LogMessage &message) {
    if (message.channel == Channel::status) {
        _env->statusMessage(FString{message.text});
        return;
    }
    // The server's messages (addresses, tokens) are the host's.
    if (message.channel == Channel::server && _sharedSessionGuest) {
        return;
    }
    auto name = std::string{"medit"};
    for (auto &tab : _consoleTabs) {
        if (std::find(tab.channels.begin(),
                      tab.channels.end(),
                      message.channel) != tab.channels.end()) {
            name = tab.name;
        }
    }
    const auto error = message.level >= LogLevel::error;
    consoleWrite(
        name,
        FString{message.text, error ? Palette::error : Palette::standard});
    // An error from medit is shown (the focus stays where the user types),
    // on its tab unless a command is writing to another.
    if (error && name == "medit") {
        if (!_env->showConsole() || _env->consoleCommands().size() == 0) {
            showConsoleTab(name);
        }
        showConsole(false);
    }
}

void MainWindow::drawConsoleBar(IScreen &screen) {
    screen.draw(0, _layout.editorHeight, _splitString);
    _consoleTabSpans.clear();
    auto x = size_t{1};
    for (size_t i = 0; i < _consoleTabs.size(); ++i) {
        auto &tab = _consoleTabs.at(i);
        if (!tab.always && !tab.used) {
            continue;
        }
        const auto current = i == _currentConsoleTab;
        auto text = FString{" " + tab.label,
                            current ? Palette::standard : Palette::comment};
        if (tab.unread) {
            text += FString{"•", tab.error ? Palette::error : Palette::string};
        }
        text += FString{" ", current ? Palette::standard : Palette::comment};
        if (x + text.size() + 1 >= width()) {
            break;
        }
        screen.draw(x, _layout.editorHeight, text);
        _consoleTabSpans.push_back({x, x + text.size(), i});
        x += text.size() + 1;
    }
}

void MainWindow::showConsole(bool focus) {
    if (!_options.console) {
        return;
    }
    _env->showConsole(true);
    if (focus) {
        _inputFocus = _console.get();
    }
}

void MainWindow::splitEditor() {
    auto &buffer = _editors.back()->buffer();
    _editors.push_back(
        std::make_unique<Editor>(this, buffer.shared_from_this()));
    _editors.back()->showLines(_options.lineNumbers);
    _editors.back()->showScrollbar(true);
    _editors.back()->showHeader(true, _env->core().project().settings().root);
    _editors.back()->human(_human);
    _editors.back()->mode(createNormalMode(_human));
    applyEditorSettings(*_editors.back());
}

void MainWindow::applyEditorSettings() {
    auto &settings = _env->core().project().settings();
    // Only a changed setting is applied, so that a toggle is kept until the
    // setting itself changes. The global settings are already in `settings`
    // (see ProjectSettings::load).
    if (!_appliedTabWidth || *_appliedTabWidth != settings.tabWidth) {
        _appliedTabWidth = settings.tabWidth;
        _tabWidth = settings.tabWidth ? settings.tabWidth : defaultTabWidth;
    }
    if (!_appliedVerticalMovement ||
        *_appliedVerticalMovement != settings.verticalMovement) {
        _appliedVerticalMovement = settings.verticalMovement;
        const auto &value = settings.verticalMovement;
        if (!value.empty() && value != "column" && value != "character") {
            statusMessage(FString{"vertical_movement should be \"column\" or "
                                  "\"character\", not \"" +
                                  value + "\""});
        }
        _verticalByColumn = value != "character";
    }
    if (const auto &keymap =
            _keymapOverride ? *_keymapOverride : settings.keymap;
        !_appliedKeymap || *_appliedKeymap != keymap) {
        _appliedKeymap = keymap;
        if (!keymap.empty() && keymap != "vim" && keymap != "human") {
            statusMessage(
                FString{"keymap should be \"vim\" or \"human\", not \"" +
                        keymap + "\""});
        }
        applyKeymap(keymap == "human");
    }
    if (!_appliedGitBlame || *_appliedGitBlame != settings.gitBlame) {
        _appliedGitBlame = settings.gitBlame;
        _gitBlame = settings.gitBlame == "on";
    }
    ctrlShortcutsFirst = settings.ctrlKeys != "vim";
    _sidebar.asciiSigns(settings.signs == "ascii");
    _completeView->asciiFrame(settings.signs == "ascii");
    autoCloseBrace(settings.autoCloseBrace != "off");
    for (auto &editor : _editors) {
        applyEditorSettings(*editor);
    }
    applyEditorSettings(*_console);
}

void MainWindow::applyEditorSettings(Editor &editor) {
    editor.bufferView().tabWidth(_tabWidth);
    // The editors only: the console keeps its own.
    if (&editor != _console.get()) {
        editor.bufferView().columnLimit(
            _env->core().project().settings().columnLimit.value_or(80));
    }
    editor.bufferView().asciiSigns(_env->core().project().settings().signs ==
                                   "ascii");
    if (editor.verticalByColumn() != _verticalByColumn) {
        editor.verticalByColumn(_verticalByColumn);
    }
}

std::string MainWindow::keepGlobalSetting(std::string_view key,
                                          const std::string &value) {
    if (_sharedSession) {
        // The settings file is the host's, and every window applies it.
        return " (for you, in this session)";
    }
    for (auto &setting : settingsSchema()) {
        if (setting.key != key) {
            continue;
        }
        const auto path = globalSettingsPath();
        auto error = path.empty() ? std::string{"no home directory"}
                                  : writeSetting(path.string(), setting, value);
        if (!error.empty()) {
            return " (not saved: " + error + ")";
        }
        if (!_env->core().project().settings().settingsPath.empty()) {
            // The project's own value goes first when it is read again.
            auto json = Json{};
            try {
                json = Json::LoadFile(
                    _env->core().project().settings().settingsPath.string());
            }
            catch (...) {
            }
            if (settingValue(json, setting)) {
                return " (the project sets " + std::string{key} + " itself)";
            }
        }
    }
    return {};
}

void MainWindow::applyKeymap(bool human) {
    const auto changed = human != _human;
    _human = human;
    if (human) {
        _humanHintUntil = std::chrono::steady_clock::now() + _humanHintDuration;
        // Drawn again without the hint when its time is up.
        auto &context = _env->context();
        context.timer().setTimeout(
            _humanHintDuration,
            [gui = &context.guiQueue(), alive = std::weak_ptr{_alive}, this] {
                gui->addTask([alive, this] {
                    if (!alive.expired()) {
                        triggerRedraw();
                    }
                });
            });
    }
    if (!changed) {
        return;
    }
    for (auto &editor : _editors) {
        editor->human(_human);
        editor->mode(createNormalMode(_human));
    }
    triggerRedraw();
}

void MainWindow::showWelcome() {
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    _welcome = std::make_unique<WelcomeView>(this, [this] { return _human; });
    _welcomeBuffer = editor->buffer().shared_from_this();
    _welcomeRevision = editor->buffer().history().revision();
    triggerRedraw();
}

bool MainWindow::isWelcomeShown() {
    if (!_welcome) {
        return false;
    }
    // Over the lounge: for as long as nobody has written in it (also again
    // when it is emptied), and gone when the editor shows something else
    if (auto lounge = _welcomeBuffer.lock();
        lounge && lounge == _env->core().existingLounge()) {
        auto *editor = currentEditor();
        return editor && &editor->buffer() == lounge.get() &&
               lounge->text().empty();
    }
    // Gone for good once the editor shows something else or it changes.
    auto buffer = _welcomeBuffer.lock();
    auto *editor = currentEditor();
    if (!buffer || !editor || &editor->buffer() != buffer.get() ||
        buffer->history().revision() != _welcomeRevision) {
        _welcome.reset();
        return false;
    }
    return true;
}

bool MainWindow::mayUse(const std::filesystem::path &path,
                        std::string_view what) {
    // An editor kept to its own document (on a web page)
    if (_options.ownDocument && path != _ownDocument) {
        statusMessage(FString{std::string{what} +
                                  ": this editor is kept to its own document",
                              Palette::error});
        return false;
    }
    // The same rule as the window's file system (RestrictedFileSystem)
    auto *restricted = dynamic_cast<RestrictedFileSystem *>(&fileSystem());
    if (!restricted || restricted->allows(path)) {
        return true;
    }
    statusMessage(FString{std::string{what} + ": " + path.string() +
                              " is outside what guests may reach (the "
                              "project and share_allowed_paths)",
                          Palette::error});
    return false;
}

IFileSystem &MainWindow::fileSystem() {
    auto &core = _env->core();
    const auto &settings = core.project().settings();
    if (!_sharedSessionGuest || settings.shareOutsideProject == "on") {
        return core.fileSystem();
    }
    // The project, and the folders share_allowed_paths lists
    auto roots = std::vector<std::filesystem::path>{settings.root};
    auto rest = std::string_view{settings.shareAllowedPaths};
    while (!rest.empty()) {
        const auto end = rest.find(':');
        auto folder = std::string{rest.substr(0, end)};
        rest = end == std::string_view::npos ? std::string_view{}
                                             : rest.substr(end + 1);
        if (folder.empty()) {
            continue;
        }
        const auto *home = std::getenv("HOME");
        if (home && (folder == "~" || folder.starts_with("~/"))) {
            folder = std::string{home} + folder.substr(1);
        }
        auto path = std::filesystem::path{folder};
        roots.push_back(path.is_relative() ? settings.root / path : path);
    }
    // Never medit's own settings, whatever the folders (the host's)
    auto denied = std::vector<std::filesystem::path>{};
    if (auto global = globalSettingsPath(); !global.empty()) {
        denied.push_back(global.parent_path());
    }
    return core.restrictedFileSystem(std::move(roots), std::move(denied));
}

bool MainWindow::mayRestart(std::string_view what) {
    if (!_sharedSessionGuest) {
        return true;
    }
    statusMessage(FString{std::string{what} +
                              ": not for a guest; it would restart medit for "
                              "everyone",
                          Palette::error});
    return false;
}

void MainWindow::userId(size_t id) {
    _userId = id;
    if (_userName.empty()) {
        _userName = "user " + std::to_string(id);
    }
    _env->core().presence({
        .user = id,
        .name = _userName,
        .state =
            [this] {
                auto state = PresenceState{};
                if (auto *editor = currentEditor()) {
                    state.buffer = &editor->buffer();
                    state.cursor = editor->cursor().pos();
                    if (auto anchor = editor->selectionAnchor()) {
                        state.anchor = anchor->pos();
                    }
                }
                return state;
            },
        .redraw = [this] { triggerRedraw(); },
    });
}

void MainWindow::userName(std::string name) {
    _userName = std::move(name);
    if (_userId) {
        userId(_userId); // Shown again with the name
    }
}

void MainWindow::showOthers() {
    auto &core = _env->core();
    for (auto &editor : _editors) {
        auto others = std::vector<Editor::OtherCursor>{};
        for (auto &[id, presence] : core.presences()) {
            if (id == _userId || !presence.state) {
                continue;
            }
            const auto state = presence.state();
            if (state.buffer != &editor->buffer()) {
                continue;
            }
            others.push_back({
                .cursor = state.cursor,
                .anchor = state.anchor,
                .colour = static_cast<int>(id % Palette::userColours),
                .name = presence.name,
            });
        }
        editor->otherCursors(std::move(others));
    }
}

void MainWindow::copyToClipboard(std::string text) {
    _screen.clipboardData(std::move(text));
}

void MainWindow::handleEvent(const Event &event) {
    if (auto key = std::get_if<KeyEvent>(&event)) {
        _env->key(*key);
        keyPress(_env);
        resize();
    }
    if (auto paste = std::get_if<PasteEvent>(&event)) {
        this->paste(paste->text);
    }
    if (auto size = std::get_if<ResizeEvent>(&event)) {
        resize(size->width, size->height);
    }
    if (auto mouse = std::get_if<MouseDownEvent>(&event)) {
        mouseDown(mouse->x, mouse->y);
    }
    if (auto mouse = std::get_if<MouseMoveEvent>(&event)) {
        mouseMove(mouse->x, mouse->y);
    }
    if (auto mouse = std::get_if<MouseUpEvent>(&event)) {
        mouseUp(mouse->x, mouse->y);
    }
    if (auto wheel = std::get_if<MouseWheelEvent>(&event)) {
        mouseWheel(wheel->x, wheel->y, wheel->steps, wheel->lines);
    }
}

void MainWindow::showLounge() {
    auto *editor = currentEditor();
    if (!editor) {
        return;
    }
    auto lounge = _env->core().lounge();
    auto previous = editor->buffer().shared_from_this();
    if (previous == lounge) {
        return;
    }
    editor->buffer(lounge);
    // While nobody has written in it, the start screen says where this is.
    showWelcome();
    _welcome->note("the lounge: everyone joining starts here; write to the "
                   "others, or open a file");
    // The empty buffer the window started with is not worth keeping (as in
    // open()).
    if (previous->isUntouchedScratch() &&
        std::none_of(_editors.begin(), _editors.end(), [&](const auto &e) {
            return &e->buffer() == previous.get();
        })) {
        _env->core().files().close(previous);
    }
    updateTitle();
    triggerRedraw();
}

void MainWindow::share() {
    auto *sharing = _env->core().sharing();
    if (!sharing) {
        statusMessage(FString{"share: not possible here"});
        return;
    }
    if (sharing->isSharing()) {
        statusMessage(FString{"share: already sharing; stop_sharing stops"});
        return;
    }
    statusMessage(FString{sharing->share(_userId)});
}

void MainWindow::stopSharing() {
    auto *sharing = _env->core().sharing();
    if (!sharing || !sharing->isSharing()) {
        statusMessage(FString{"stop_sharing: not sharing"});
        return;
    }
    statusMessage(FString{sharing->stopSharing()});
}

void MainWindow::askToLetIn(std::string who,
                            std::string message,
                            std::function<void(bool)> answer) {
    showChoice(
        FString{who + " wants to join" +
                (message.empty() ? std::string{} : ": " + message)},
        [] {
            return std::vector<QuickListItem>{
                {.text = FString{"let in"}, .value = "yes"},
                {.text = FString{"turn away"}, .value = "no"},
            };
        },
        [answer](std::string value) { answer(value == "yes"); });
}

void MainWindow::quit() {
    if (_onQuit) {
        _onQuit();
        return;
    }
    quitMedit(_env->context());
}

void MainWindow::switchVimMode() {
    if (_options.lockKeymap) {
        statusMessage(FString{"the keymap is fixed here"});
        return;
    }
    const auto human = !_human;
    const auto keymap = std::string{human ? "human" : "vim"};
    // In a shared session the choice is this user's own: kept as the
    // session's keymap, not written for everyone (keepGlobalSetting).
    if (_sharedSession) {
        _keymapOverride = keymap;
    }
    else {
        _keymapOverride.reset();
    }
    _appliedKeymap = keymap;
    applyKeymap(human);
    auto message =
        std::string{human ? "human mode: typing types"
                          : "vim mode: i to type, Escape for commands"};
    message += keepGlobalSetting("keymap", keymap);
    statusMessage(FString{message});
}

void MainWindow::keymapOverride(std::string keymap) {
    _keymapOverride = std::move(keymap);
    applyEditorSettings();
}

void MainWindow::toggleGitBlame() {
    _gitBlame = !_gitBlame;
    auto message = std::string{_gitBlame ? "git blame in the status line"
                                         : "no git blame in the status line"};
    message += keepGlobalSetting("git_blame", _gitBlame ? "on" : "off");
    statusMessage(FString{message});
}

void MainWindow::toggleVerticalMovement() {
    _verticalByColumn = !_verticalByColumn;
    for (auto &editor : _editors) {
        applyEditorSettings(*editor);
    }
    applyEditorSettings(*_console);
    auto message =
        std::string{_verticalByColumn ? "j/k keep the screen column"
                                      : "j/k keep the character position"};
    message += keepGlobalSetting("vertical_movement",
                                 _verticalByColumn ? "column" : "character");
    statusMessage(FString{message});
}

bool MainWindow::closeEditor() {
    if (_currentEditor >= _editors.size()) {
        return false;
    }
    return closeEditor(*_editors.at(_currentEditor));
}

bool MainWindow::closeEditor(Editor &editor) {
    if (_editors.size() <= 1) {
        return false; // The last one stays.
    }
    auto it = std::find_if(_editors.begin(), _editors.end(), [&](auto &e) {
        return e.get() == &editor;
    });
    if (it == _editors.end()) {
        return false; // Not a split (the console).
    }
    const auto index = static_cast<size_t>(it - _editors.begin());
    // Kept until the next key: this may run from its own key handler.
    _closedEditor = *it;
    _editors.erase(it);
    // The split before it gets the focus, or the next if it was the first.
    if (_currentEditor >= index && _currentEditor > 0) {
        --_currentEditor;
    }
    _currentEditor = std::min(_currentEditor, _editors.size() - 1);
    _inputFocus = _editors.at(_currentEditor).get();
    resize();
    updateTitle();
    triggerRedraw();
    return true;
}

void MainWindow::gotoDefinition() {
    // In a results view: the result on the cursor's line.
    if (auto *editor = currentEditor();
        editor && openResult(*editor, editor->cursor().y())) {
        return;
    }
    // In a diff view: the file itself, on the line under the cursor.
    if (auto *editor = currentEditor()) {
        if (auto *diff = dynamic_cast<GitDiffFile *>(editor->buffer().file())) {
            const auto cursor = editor->cursor();
            const auto line =
                gitDiffFileLine(editor->buffer().text(), cursor.y());
            const auto x = cursor.x() > 0 ? cursor.x() - 1 : 0; // The +/-
            open(diff->file(), static_cast<int>(x), static_cast<int>(line));
            return;
        }
    }
    for (auto &navigation : _env->core().plugins().get<INavigation>()) {
        if (navigation->gotoSymbol(_env)) {
            break;
        }
    }
}

void MainWindow::format() {
    auto &editor = _env->editor();
    for (auto &format : _env->core().plugins().get<IFormat>()) {
        if (format->format(editor)) {
            break;
        }
    }
}

void MainWindow::completeOnTrigger(const KeyEvent &key) {
    if (key.key != Key::Text || key.modifiers != Modifiers::None ||
        _completeView->visible() || !currentEditor() ||
        _inputFocus != currentEditor()) {
        return;
    }
    auto *editor = currentEditor();
    // Only while typing text: in vim's normal mode `.` repeats
    const auto mode = editor->mode().name();
    if (mode != "insert" && mode != "human") {
        return;
    }
    // Member access only (`.`, `->`, `::`): servers list more (clangd also
    // `<`, `"`, `/` and `*`, for includes and comments), which would open
    // the list at every comparison or division
    const auto typed = key.symbol.toString();
    const auto cursor = editor->cursor();
    const auto before = cursor.x() >= 2 ? content(left(left(cursor))).toString()
                                        : std::string{};
    const auto isAccess = typed == "." || (typed == ">" && before == "-") ||
                          (typed == ":" && before == ":");
    if (!isAccess) {
        return;
    }
    for (auto &source : _env->core().plugins().get<ICompletionSource>()) {
        if (!source->shouldComplete(_env)) {
            continue;
        }
        // The first source that completes here decides, as in AutoComplete
        if (source->triggerCharacters(_env).find(typed) != std::string::npos) {
            autoComplete();
        }
        return;
    }
}

size_t MainWindow::requestInfo(InfoKind kind) {
    ++_info.ticket;
    _info.pending = kind;
    if (auto *editor = currentEditor()) {
        _info.editor = editor->weak_from_this();
        _info.buffer = &editor->buffer();
        _info.requestedAt = editor->cursor().pos();
    }
    return _info.ticket;
}

Editor *MainWindow::infoEditor() {
    auto editor = _info.editor.lock();
    auto *current = currentEditor();
    if (!editor || editor.get() != current ||
        &current->buffer() != _info.buffer) {
        return nullptr;
    }
    return current;
}

void MainWindow::showInfo(InfoKind kind,
                          std::vector<FString> lines,
                          size_t ticket) {
    if (ticket != _info.ticket) {
        return; // Hidden or asked again meanwhile
    }
    _info.pending = InfoKind::None;
    // Not over another editor or file than the one it was asked in
    auto *editor = infoEditor();
    if (!editor || lines.empty() || kind == InfoKind::None) {
        hideInfo();
        return;
    }
    _info.kind = kind;
    _info.lines = std::move(lines);
    _info.anchor = _info.requestedAt;
    triggerRedraw();
}

void MainWindow::hideInfo() {
    ++_info.ticket;
    _info.pending = InfoKind::None;
    if (_info.kind != InfoKind::None) {
        _info.kind = InfoKind::None;
        _info.lines.clear();
        triggerRedraw();
    }
}

void MainWindow::signatureOnTyping(const KeyEvent &key) {
    const auto shown = _info.kind == InfoKind::Signature;
    const auto typed = key.key == Key::Text && key.modifiers == Modifiers::None;
    if (shown && typed && key.symbol == ')') {
        hideInfo();
        return;
    }
    const auto opens = typed && (key.symbol == '(' || key.symbol == ',');
    const auto edits = typed || key.key == Key::Backspace ||
                       key.key == Key::Delete || key.key == Key::Left ||
                       key.key == Key::Right;
    if (!opens && !(shown && edits)) {
        return;
    }
    auto &commands = StandardCommands::get().namedCommands;
    if (auto found = commands.find("signature_help");
        found != commands.end() && found->second.f) {
        found->second.f(_env);
    }
}

void MainWindow::drawInfo(IScreen &screen) {
    if (_info.kind == InfoKind::None || _info.lines.empty()) {
        return;
    }
    // Only over the editor and file it was asked in (another may have the
    // focus now: the palette, another split)
    auto *editor = infoEditor();
    if (!editor || editor->width() < 12) {
        return;
    }
    // Framed, at most 10 rows of text (and what fits in the editor beside
    // the cursor's row) and as wide as the editor allows; above the cursor's
    // row if there is room, else below it. Measured in columns: a wide
    // character takes two.
    const auto at = editor->screenPositionFromCursor(_info.anchor);
    const auto top = editor->bufferView().y();
    const auto bottom = top + editor->bufferView().height();
    if (at.y() < top || at.y() >= bottom) {
        return; // Scrolled out of view
    }
    const auto roomAbove = at.y() - top;
    const auto roomBelow = bottom - at.y() - 1;
    const auto room = std::max(roomAbove, roomBelow);
    if (room < 3) {
        return;
    }
    const auto rows = std::min<size_t>({_info.lines.size(), 10, room - 2});
    auto inner = size_t{0};
    for (size_t i = 0; i < rows; ++i) {
        inner = std::max(inner, textColumns(_info.lines[i]));
    }
    inner = std::min(inner + 2, editor->width() - 2);
    auto y = roomAbove >= rows + 2 ? at.y() - rows - 2 : at.y() + 1;
    auto x = std::max(at.x(), editor->x());
    if (x + inner + 2 > editor->x() + editor->width()) {
        x = editor->x() + editor->width() - inner - 2;
    }
    drawFrame(screen,
              x,
              y,
              inner + 2,
              rows + 2,
              _env->core().project().settings().signs == "ascii");
    for (size_t i = 0; i < rows; ++i) {
        auto text = FString{" ", Palette::standard};
        text += visibleColumns(_info.lines[i], 0, inner - 2);
        if (const auto columns = textColumns(text); columns < inner) {
            text += FString{inner - columns, FChar{' ', Palette::standard}};
        }
        screen.draw(x + 1, y + 1 + i, text);
    }
}

void MainWindow::autoComplete() {
    if (auto editor = currentEditor()) {
        editor->cursor(fix(editor->cursor()));

        Cursor cursor = editor->cursor();
        _completeView->setCursor(cursor, *editor);
        _completeView->triggerShow(_env);
    }
}

void MainWindow::showListPopup(std::shared_ptr<QuickList> list,
                               FString title,
                               std::function<void()> cancelled) {
    auto popup = std::make_shared<Popup>(this, std::move(title));
    popup->content(std::make_shared<QuickListControl>(list));
    popup->maxSize(100, 24);
    // Closed some other way than Enter or Escape (Ctrl+W, another popup):
    // as if cancelled.
    popup->onClose([list = list.get(), cancelled = std::move(cancelled)] {
        if (list->visible()) {
            list->visible(false);
            cancelled();
        }
    });
    _listPopup = popup;
    showPopup(popup);
}

void MainWindow::closeListPopup() {
    if (auto popup = _listPopup.lock()) {
        popup->close();
    }
    _listPopup.reset();
}

std::string MainWindow::buildStatus() const {
    auto &project = _env->core().project();
    const auto &settings = project.settings();
    auto ret = std::string{};
    if (settings.configurations.size() > 1) {
        ret = settings.configuration;
    }
    if (auto *target = project.currentTarget()) {
        ret += (ret.empty() ? "" : " · ") + target->name;
    }
    return ret;
}

void MainWindow::selectTarget() {
    auto &project = _env->core().project();
    auto &targets = project.runTargets();
    // A test program's suites and cases, listed in the background.
    for (auto &target : targets.targets()) {
        if (target.kind == RunTarget::Test) {
            targets.listSuites(target.id);
        }
    }
    _targetsChanged = targets.subscribe([this] { updateChoice(); });
    const auto file =
        currentEditor() ? currentEditor()->path() : std::filesystem::path{};
    showChoice(
        FString{"Run target"},
        [&project, file] {
            auto items = std::vector<QuickListItem>{};
            const auto *current = project.currentTarget();
            auto &targets = project.runTargets();
            // The targets of the current file first, each test with its
            // suites and cases.
            auto ordered = std::vector<const RunTarget *>{};
            auto later = std::vector<const RunTarget *>{};
            auto inFile = false;
            for (auto &target : targets.targets()) {
                if (target.kind == RunTarget::Test ||
                    target.kind == RunTarget::Executable) {
                    inFile = std::find(target.sources.begin(),
                                       target.sources.end(),
                                       file) != target.sources.end();
                }
                (inFile ? ordered : later).push_back(&target);
            }
            ordered.insert(ordered.end(), later.begin(), later.end());
            for (auto *pointer : ordered) {
                auto &target = *pointer;
                auto indent = std::string{};
                auto kind = std::string{};
                switch (target.kind) {
                case RunTarget::Executable:
                    kind = "program";
                    break;
                case RunTarget::Test:
                    kind = targets.isListing(target.id) ? "test, listing..."
                                                        : "test";
                    break;
                case RunTarget::TestSuite:
                    indent = "  ";
                    kind = "suite";
                    break;
                case RunTarget::TestCase:
                    indent = "    ";
                    kind = "case";
                    break;
                }
                if (std::find(target.sources.begin(),
                              target.sources.end(),
                              file) != target.sources.end()) {
                    kind += ", this file";
                }
                if (current && current->id == target.id) {
                    kind += ", current";
                }
                items.push_back({
                    .text = FString{indent + target.name},
                    .value = target.id,
                    .emphasisStart = indent.size(),
                    .hint = FString{kind, Palette::comment},
                });
            }
            if (items.empty()) {
                const auto &error = targets.error();
                items.push_back({
                    .text = FString{error.empty() ? "No targets" : error,
                                    Palette::comment},
                    .value = "",
                    .emphasisStart = 0,
                    .hint = {},
                });
            }
            return items;
        },
        [this, &project](std::string id) {
            _targetsChanged.reset();
            if (auto error = project.selectTarget(id); !error.empty()) {
                statusMessage(FString{error});
                return;
            }
            statusMessage(FString{"run target: " + id});
        });
}

void MainWindow::selectConfiguration() {
    auto &project = _env->core().project();
    showChoice(
        FString{"Configuration"},
        [&project] {
            auto items = std::vector<QuickListItem>{};
            const auto &settings = project.settings();
            for (auto &name : settings.configurations) {
                const auto current = name == settings.configuration;
                items.push_back({
                    .text = FString{name},
                    .value = name,
                    .emphasisStart = 0,
                    .hint = FString{current ? "current" : "", Palette::comment},
                });
            }
            return items;
        },
        [this, &project](std::string name) {
            if (auto error = project.selectConfiguration(name);
                !error.empty()) {
                statusMessage(FString{error});
                return;
            }
            statusMessage(FString{"configuration: " + name});
        });
}

void MainWindow::showChoice(
    FString title,
    std::function<std::vector<QuickListItem>()> populate,
    std::function<void(std::string)> chosen) {
    _choice = std::make_shared<QuickList>(this, std::move(populate));
    _choice->mode(createInsertMode());
    _choice->showLines(false);
    auto *list = _choice.get();
    _choice->callback([this, list, chosen = std::move(chosen)](auto &&value) {
        list->visible(false);
        closeListPopup();
        resetFocus();
        if (!value.empty()) {
            chosen(value.string());
        }
    });
    _choice->visible(true);
    showListPopup(_choice, std::move(title), [this] { resetFocus(); });
}

void MainWindow::updateChoice() {
    if (_choice && _choice->visible()) {
        _choice->updateList();
        triggerRedraw();
    }
}

void MainWindow::showLocator() {
    _env->core().project().refresh();
    _locator->visible(true);
    showListPopup(_locator, FString{"Open file"}, [this] { resetFocus(); });
}

void MainWindow::showFileSwitcher() {
    _fileSwitcher->visible(true);
    _inputFocus = _fileSwitcher.get();
}

void MainWindow::options(Options options) {
    _options = options;
    if (_options.ownDocument) {
        if (auto *editor = currentEditor()) {
            _ownDocument = editor->buffer().path();
        }
    }
    for (auto &editor : _editors) {
        editor->showLines(_options.lineNumbers);
        editor->buffer().readOnly(_options.readOnly);
    }
    if (!_options.console) {
        _env->showConsole(false);
    }
    resize();
    triggerRedraw();
}

void MainWindow::showCommandPalette() {
    if (!_options.palette) {
        return;
    }
    _paletteFromSidebar = _inputFocus == &_sidebar;
    _commandPalette->visible(true);
    showListPopup(_commandPalette, FString{"Commands"}, [this] {
        if (_paletteFromSidebar) {
            focusSidebar();
        }
    });
}

void MainWindow::focusSidebar() {
    if (!_options.sidebar) {
        return;
    }
    if (!_sidebarRequested) {
        _sidebarRequested = true;
        updateSidebarFiles();
        _env->core().project().refresh(); // Never scans on this thread.
        resize();
    }
    // A panel hidden for lack of space cannot take focus.
    if (_sidebar.visible()) {
        _inputFocus = &_sidebar;
    }
    triggerRedraw();
}

void MainWindow::toggleSidebar() {
    if (!_options.sidebar) {
        return;
    }
    if (!_sidebarRequested) {
        focusSidebar();
        return;
    }
    _sidebarRequested = false;
    resize();
    if (_inputFocus == &_sidebar) {
        resetFocus();
    }
    triggerRedraw();
}
