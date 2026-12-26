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
#include "language/previewing.h"
#include "language/suggesting.h"
#include "searching.h"
#include "typing.h"
#include "view/scroll.h"
#include "workspace.h"

#include <stdlib.h>

static size_t word_near_cursor(void) {
    const Buffer *buffer = app.side->editor.buffer;
    size_t head = app.side->editor.selections[0].head;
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

        if (app.side == &app.left) {
            ask_for_suggestions(0);
        }
        return true;
    case COMMAND_DESCRIBE:
        leave_find_field();
        describe_at(app.side, word_near_cursor(), false);
        return true;
    case COMMAND_DEFINE:
        leave_find_field();
        define_at(word_near_cursor(), app.side->editor.selections[0].head);
        return true;
    case COMMAND_GO_BACK:
        go_back();
        return true;
    case COMMAND_FOCUS_LEFT:
        focus_side(&app.left);
        return true;
    case COMMAND_FOCUS_RIGHT:
        if (app.right.path) {
            focus_side(&app.right);
        }
        return true;
    case COMMAND_NEXT_PROBLEM:
        go_to_problem(true);
        return true;
    case COMMAND_PREVIOUS_PROBLEM:
        go_to_problem(false);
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
            size_t head = app.side->editor.selections[0].head;
            editor_select(&app.side->editor, head, head);
        }
        return true;
    case COMMAND_ZOOM_IN:
        set_font_size(app.font_size + 1);
        return true;
    case COMMAND_ZOOM_OUT:
        set_font_size(app.font_size - 1);
        return true;
    case COMMAND_ZOOM_RESET:
        set_font_size(DEFAULT_FONT_SIZE);
        return true;
    default:
        return false;
    }
}

static bool only_reads(Command command) {
    return command_moves(command) || command == COMMAND_SELECT_ALL || command == COMMAND_SELECT_LINE ||
           command == COMMAND_COPY;
}

bool app_allows(Command command) {
    return current_tab() || command == COMMAND_OPEN || command == COMMAND_NEW || command == COMMAND_PANEL ||
           (has_panel() && command_edits(command));
}

static void run_command(Command command, bool extend) {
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

    uint64_t before = app.left.editor.revision;

    if (has_preview() && !extend && run_in_preview(command)) {
        return;
    }

    if (command == COMMAND_COPY && copy_from_popup()) {
        return;
    }

    clear_marks();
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

    if (run_app_command(command)) {
        refresh(before);
        return;
    }

    Editor *editor = focused();

    if (editor == &app.right.editor && !only_reads(command)) {
        return;
    }

    uint64_t field_before = find_field()->revision;
    editor_run(editor, command, extend, view_page(&app.side->view));

    if (editor == find_field()) {
        if (editor->revision != field_before) {
            update_find();
        }
    } else if (command != COMMAND_SELECT_ALL && command != COMMAND_COPY) {
        scroll_to_cursor(&app.side->view, &app.side->editor, REVEAL_NEAREST);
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
    if (has_panel() && (key == KEY_ENTER || key == KEY_TAB)) {
        if (key == KEY_ENTER) {
            run_selected();
        }

        return true;
    }

    if (is_starting() && key == KEY_ENTER && modifiers == 0) {
        run_command(COMMAND_OPEN, false);
        return true;
    }

    bool in_field = in_find_field();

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
