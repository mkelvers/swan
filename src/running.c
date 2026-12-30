#include "actions/commanding.h"
#include "app.h"
#include "documents/opening.h"
#include "documents/saving.h"
#include "documents/starting.h"
#include "documents/tabs.h"
#include "editor/keymap.h"
#include "editor/text/walk.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/suggesting.h"
#include "mouse.h"
#include "searching.h"
#include "settings/applying.h"
#include "settings/settings.h"
#include "sidebar/acting.h"
#include "sidebar/menu.h"
#include "sidebar/naming.h"
#include "sidebar/sidebar.h"
#include "typing.h"
#include "view/scroll.h"
#include "workspace.h"

#include <stdlib.h>

static size_t word_near_cursor(void) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t head = app.left.editor.selections[0].head;
    size_t before = head > 0 ? walk_previous(buffer, head) : 0;

    return !walk_is_word(buffer, head) && walk_is_word(buffer, before) ? before : head;
}

static bool run_app_command(Command command) {
    if (command >= COMMAND_FIRST_TAB && command <= COMMAND_NINTH_TAB) {
        size_t index = command - COMMAND_FIRST_TAB;

        if (index < tab_count()) {
            show_tab(tab_at(index));
        }

        return true;
    }

    switch (command) {
    case COMMAND_SUGGEST:
        leave_find_field();
        ask_for_suggestions(0);
        return true;
    case COMMAND_DESCRIBE:
        leave_find_field();
        describe_at(word_near_cursor(), false);
        return true;
    case COMMAND_DEFINE:
        leave_find_field();
        define_at(word_near_cursor(), app.left.editor.selections[0].head);
        return true;
    case COMMAND_GO_BACK:
        go_back();
        return true;
    case COMMAND_NEXT_PROBLEM:
        go_to_problem(true);
        return true;
    case COMMAND_PREVIOUS_PROBLEM:
        go_to_problem(false);
        return true;
    case COMMAND_SIDEBAR:
        leave_find_field();
        enter_sidebar();
        return true;
    case COMMAND_NEW:
        new_document();
        return true;
    case COMMAND_OPEN: {
        char *path = platform_choose_open(workspace_folder());

        if (path) {
            app_open(path);
        }

        free(path);
        return true;
    }
    case COMMAND_SAVE:
        save_tab(current_tab(), false);
        return true;
    case COMMAND_SAVE_AS:
        save_tab(current_tab(), true);
        return true;
    case COMMAND_FIND:
        open_find();
        return true;
    case COMMAND_FIND_NEXT:
        find_again(true);
        return true;
    case COMMAND_FIND_PREVIOUS:
        find_again(false);
        return true;
    case COMMAND_CANCEL:
        if (is_finding()) {
            close_find();
        } else {
            size_t head = app.left.editor.selections[0].head;
            editor_select(&app.left.editor, head, head);
        }
        return true;
    case COMMAND_ZOOM_IN:
        zoom_to(app.font_size + 1);
        return true;
    case COMMAND_ZOOM_OUT:
        zoom_to(app.font_size - 1);
        return true;
    case COMMAND_ZOOM_RESET:
        zoom_to((float)setting_at(SETTING_FONT_SIZE)->initial);
        return true;
    default:
        return false;
    }
}

static bool needs_file(Command command) {
    return command == COMMAND_SAVE || command == COMMAND_SAVE_AS || command == COMMAND_SUGGEST ||
           command == COMMAND_DESCRIBE || command == COMMAND_DEFINE || command == COMMAND_NEXT_PROBLEM ||
           command == COMMAND_PREVIOUS_PROBLEM;
}

static bool run_in_listing(Command command) {
    if (!current_listing() || in_find_field()) {
        return false;
    }

    if (command == COMMAND_NEWLINE) {
        open_from_listing(app.left.editor.selections[0].head);
        return true;
    }

    return move_in_listing(command);
}

bool app_allows(Command command) {
    if (command == COMMAND_ZOOM_IN || command == COMMAND_ZOOM_OUT || command == COMMAND_ZOOM_RESET) {
        return true;
    }

    if (command == COMMAND_SIDEBAR) {
        return workspace_folder();
    }

    if (current_listing() && needs_file(command)) {
        return false;
    }

    return current_tab() || command == COMMAND_OPEN || command == COMMAND_NEW || command == COMMAND_PANEL ||
           (has_panel() && command_edits(command)) ||
           ((in_sidebar() || is_naming()) && (command_edits(command) || command == COMMAND_CANCEL));
}

// The user can do these and still wait for a definition.
static bool leaves_place(Command command) {
    switch (command) {
    case COMMAND_NONE:
    case COMMAND_COPY:
    case COMMAND_SAVE:
    case COMMAND_ZOOM_IN:
    case COMMAND_ZOOM_OUT:
    case COMMAND_ZOOM_RESET:
        return false;
    default:
        return true;
    }
}

static void run_command(Command command, bool extend) {
    if (leaves_place(command)) {
        forget_definition();
    }

    if (command == COMMAND_CANCEL && cancel_drag()) {
        return;
    }

    if (has_menu()) {
        if (run_in_menu(command)) {
            return;
        }

        close_menu();
    }

    if (is_naming()) {
        if (run_in_name(command, extend)) {
            return;
        }

        cancel_name();
    }

    if (command == COMMAND_PANEL) {
        toggle_panel();
        return;
    }

    if (has_panel()) {
        if (run_in_panel(command, extend)) {
            return;
        }

        close_panel();
    }

    if (!app_allows(command)) {
        return;
    }

    if (in_sidebar()) {
        if (run_in_sidebar(command, extend)) {
            return;
        }

        leave_rows();
    }

    uint64_t before = app.left.editor.revision;

    if (command == COMMAND_COPY && copy_from_popup()) {
        return;
    }

    leave_link();
    bool popup = has_popup();
    close_popup();

    if (popup && command == COMMAND_CANCEL) {
        return;
    }

    if (suggestions_visible() && !extend && run_in_suggestions(command)) {
        refresh(before);
        return;
    }

    if (command != COMMAND_DELETE_LEFT) {
        close_suggestions();
    }

    if (run_app_command(command) || (!extend && run_in_listing(command))) {
        refresh(before);
        return;
    }

    Editor *editor = focused();
    uint64_t field_before = find_field()->revision;
    editor_run(editor, command, extend, view_page(&app.left.view));

    if (editor == find_field()) {
        if (editor->revision != field_before) {
            update_find();
        }
    } else if (command != COMMAND_SELECT_ALL && command != COMMAND_COPY) {
        scroll_to_cursor(&app.left.view, &app.left.editor, REVEAL_NEAREST);
    }

    refresh(before);

    if (command == COMMAND_DELETE_LEFT) {
        suggest_after_deleting();
    }
}

void app_command(Command command) {
    run_command(command, false);
}

bool app_key(uint32_t key, unsigned modifiers) {
    if (in_sidebar()) {
        forget_definition();
    }

    if (has_panel() && (key == KEY_ENTER || key == KEY_TAB)) {
        if (key == KEY_ENTER) {
            run_selected();
        }

        return true;
    }

    if ((has_menu() || is_naming()) && (key == KEY_ENTER || key == KEY_TAB)) {
        if (key == KEY_ENTER && has_menu()) {
            choose_in_menu();
        } else if (key == KEY_ENTER) {
            finish_name();
        }

        return true;
    }

    if (is_starting() && key == KEY_ENTER && modifiers == 0) {
        run_command(COMMAND_OPEN, false);
        return true;
    }

    if (in_sidebar() && key == KEY_ENTER && modifiers == 0) {
        act(ACT_RENAME);
        return true;
    }

    if (in_sidebar() && key == 'd' && modifiers == MODIFIER_COMMAND) {
        act(ACT_DUPLICATE);
        return true;
    }

    bool in_field = !in_sidebar() && in_find_field();

    if (in_field && key == KEY_ENTER) {
        run_command(modifiers & MODIFIER_SHIFT ? COMMAND_FIND_PREVIOUS : COMMAND_FIND_NEXT, false);
        return true;
    }

    if (in_field && key == KEY_TAB) {
        leave_find_field();
        refresh(app.left.editor.revision);
        return true;
    }

    bool extend;
    Command command = keymap_command(key, modifiers, &extend);

    if (command == COMMAND_NONE) {
        return false;
    }

    run_command(command, extend);

    return true;
}
