// Copyright Mattias Larsson Sköld

#include "parentmode.h"
#include "keys/event.h"
#include "mode.h"
#include "script/standardcommands.h"
#include "views/mainwindow.h"

std::shared_ptr<IMode> createParentMode() {
    auto &sc = StandardCommands::get();
    // Binds `key` to `f` as before, and shows `key` as the shortcut of the
    // command `name` (e.g. in the command palette). Only for display.
    auto named = [&sc](KeyEvent key, CommandT f, const std::string &name) {
        sc.shortcut(name, key);
        return std::pair<KeyMatch, CommandT>{key, std::move(f)};
    };
    auto map = KeyMap{{
        named(KeyEvent{Key::F1}, sc.f("hover"), "hover"),
        // The language server's fixes and refactorings at the cursor
        named(KeyEvent{Key::KeyCombination, '\n', Modifiers::Alt},
              sc.f("code_actions"),
              "code_actions"),
        named(KeyEvent{Key::F2}, sc.f("goto_definition"), "goto_definition"),
        named(KeyEvent{Key::F4}, sc.switch_header, "switch_header"),
        named(KeyEvent{Key::F5}, sc.debug_run, "debug_run"),
        named(KeyEvent{Key::F5, {}, Modifiers::Ctrl}, sc.run, "run"),
        // The matches of the last search, or the annotations.
        named(KeyEvent{Key::F8}, sc.f("next"), "next"),
        named(KeyEvent{Key::F8, {}, Modifiers::Shift},
              sc.f("previous"),
              "previous"),
        named(KeyEvent{Key::KeyCombination, 'F', Modifiers::Ctrl},
              sc.f("find"),
              "find"),
        named(KeyEvent{Key::KeyCombination, 'B', Modifiers::Alt},
              sc.f("toggle_bookmark"),
              "toggle_bookmark"),
        named(KeyEvent{Key::KeyCombination, 'N', Modifiers::Alt},
              sc.f("next_bookmark"),
              "next_bookmark"),
        named(KeyEvent{Key::KeyCombination, 'P', Modifiers::Alt},
              sc.f("previous_bookmark"),
              "previous_bookmark"),
        named(KeyEvent{Key::KeyCombination, 'H', Modifiers::Ctrl},
              sc.f("replace"),
              "replace"),
        named(KeyEvent{Key::KeyCombination, 'F', Modifiers::Alt},
              sc.f("find_in_project"),
              "find_in_project"),
        named(KeyEvent{Key::F12}, sc.f("find_references"), "find_references"),
        named(KeyEvent{Key::F9},
              sc.debug_toggle_breakpoint,
              "debug_toggle_breakpoint"),
        named(KeyEvent{Key::F10}, sc.debug_step_over, "debug_step_over"),
        named(KeyEvent{Key::F11}, sc.debug_step_into, "debug_step_into"),
        //        {KeyEvent{Key::F11, {}, Modifiers::Ctrl}, sc.debug_step_out},
        //        // TODO: This does not work
        named(KeyEvent{Key::Home}, {sc.home}, "home"),
        named(KeyEvent{Key::End}, {sc.end}, "end"),
        named(KeyEvent{Key::PageUp}, {sc.page_up}, "page_up"),
        named(KeyEvent{Key::PageDown}, {sc.page_down}, "page_down"),
        // Ctrl+T and Ctrl+G are handled by the main window, from any focus.
        named(KeyEvent{Key::KeyCombination, 'E', Modifiers::Ctrl},
              sc.f("switch_editor"),
              "switch_editor"),
        named(KeyEvent{Key::KeyCombination, '7', Modifiers::Ctrl},
              sc.toggle_comment,
              "toggle_comment"),
        //        {KeyEvent{Key::KeyCombination, 'O', Modifiers::Ctrl},
        //         {[](Ptr env) { env->mainWindow().showOpen(); }}},
        //         {KeyEvent{ey::KeyCombination, 'O', Modifiers::Ctrl |
        //         Modifiers::Alt},
        //          sc.f("browse_files")},
        named(KeyEvent{Key::KeyCombination, 'O', Modifiers::Ctrl},
              sc.f("show_locator"),
              "show_locator"),
        named(KeyEvent{Key::KeyCombination, 'S', Modifiers::Ctrl},
              sc.combine(sc.format, sc.save),
              "save"),
        named(KeyEvent{Key::KeyCombination, 'C', Modifiers::Ctrl},
              sc.f("copy"),
              "copy"),
        named(KeyEvent{Key::KeyCombination, 'X', Modifiers::Ctrl},
              sc.f("cut"),
              "cut"),
        named(KeyEvent{Key::KeyCombination, 'Z', Modifiers::Ctrl},
              sc.undo,
              "undo"),
        named(KeyEvent{Key::KeyCombination, 'Y', Modifiers::Ctrl},
              sc.redo,
              "redo"),
        named(KeyEvent{Key::KeyCombination, 'B', Modifiers::Ctrl},
              sc.combine(sc.save, sc.build),
              "build"),
        named(KeyEvent{Key::KeyCombination, 'W', Modifiers::Ctrl},
              sc.close_buffer,
              "close_buffer"),
        named(KeyEvent{Key::KeyCombination, 'K', Modifiers::Ctrl},
              sc.f("show_locator"),
              "show_locator"),
        named(KeyEvent{Key::KeyCombination, ' ', Modifiers::Ctrl},
              sc.f("auto_complete"),
              "auto_complete"),
        named(KeyEvent{Key::KeyCombination, 'R', Modifiers::Ctrl},
              sc.f("rename_symbol"),
              "rename_symbol"),
        named(KeyEvent{Key::KeyCombination, 'A', Modifiers::Ctrl},
              sc.select_all,
              "select_all"),
        named(KeyEvent{Key::KeyCombination, 'P', Modifiers::Ctrl},
              sc.f("command_palette"),
              "command_palette"),
        named(KeyEvent{Key::KeyCombination, 'N', Modifiers::Ctrl},
              sc.new_file,
              "new_file"),
        named(KeyEvent{Key::Left, {}, Modifiers::Alt}, sc.back, "back"),
        named(KeyEvent{Key::Right, {}, Modifiers::Alt}, sc.forward, "forward"),
        named(KeyEvent{Key::KeyCombination, 'L', Modifiers::Ctrl},
              sc.f("toggle_checkmark"),
              "toggle_checkmark"),
        named(KeyEvent{Key::KeyCombination, '\t', Modifiers::Ctrl},
              sc.f("next_buffer"),
              "next_buffer"),
        named(KeyEvent{Key::KeyCombination,
                       '\t',
                       static_cast<Modifiers>(
                           static_cast<int>(Modifiers::Ctrl) |
                           static_cast<int>(Modifiers::Shift))},
              sc.f("previous_buffer"),
              "previous_buffer"),
        named(KeyEvent{Key::PageDown, {}, Modifiers::Ctrl},
              sc.f("next_buffer"),
              "next_buffer"),
        named(KeyEvent{Key::PageUp, {}, Modifiers::Ctrl},
              sc.f("previous_buffer"),
              "previous_buffer"),
    }};

    map.defaultAction({});

    return std::make_shared<Mode>("parent", std::move(map));
}
