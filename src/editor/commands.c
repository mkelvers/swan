#include "commands.h"

#include "clipboard.h"
#include "cursor.h"
#include "editor/text/walk.h"
#include "lines.h"


static void move(Editor *editor, Command command, bool extend, size_t page) {
    for (size_t i = 0; i < editor->selection_count; i++) {
        Selection *selection = &editor->selections[i];
        bool collapses = !extend && selection->anchor != selection->head;

        if (collapses && (command == COMMAND_LEFT || command == COMMAND_RIGHT)) {
            size_t edge = command == COMMAND_LEFT ? selection_start(selection) : selection_end(selection);
            *selection = (Selection){edge, edge, NO_GOAL};
            continue;
        }

        size_t goal;
        size_t head = cursor_target(editor, selection, command, page, &goal);
        *selection = (Selection){extend ? selection->anchor : head, head, goal};
    }

    editor_moved(editor);
}

static size_t backspace_target(const Editor *editor, size_t head) {
    size_t line = buffer_line_at(editor->buffer, head);
    size_t start = buffer_line_start(editor->buffer, line);
    bool in_indent = head > start && head <= cursor_line_text(editor->buffer, line);
    char before;

    if (!in_indent || !buffer_read(editor->buffer, head - 1, 1, &before) || before != ' ') {
        return walk_previous(editor->buffer, head);
    }

    size_t width = (size_t)editor->tab_width;
    size_t column = walk_to_offset(editor->buffer, line, head, editor->tab_width).column;
    size_t target = head;

    for (size_t left = (column - 1) % width + 1; left > 0 && target > start; left--) {
        buffer_read(editor->buffer, target - 1, 1, &before);

        if (before != ' ') {
            break;
        }

        target--;
    }

    return target;
}

static size_t delete_target(const Editor *editor, size_t head, Command command) {
    const Buffer *buffer = editor->buffer;
    size_t line = buffer_line_at(buffer, head);

    switch (command) {
    case COMMAND_DELETE_LEFT:
        return backspace_target(editor, head);
    case COMMAND_DELETE_RIGHT:
        return walk_next(buffer, head);
    case COMMAND_DELETE_WORD_LEFT:
        return walk_word_left(buffer, head);
    case COMMAND_DELETE_WORD_RIGHT:
        return walk_word_right(buffer, head);
    case COMMAND_DELETE_LINE_LEFT: {
        size_t start = buffer_line_start(buffer, line);

        return head == start ? walk_previous(buffer, head) : start;
    }
    default: {
        size_t end = buffer_line_end(buffer, line);

        return head == end ? walk_next(buffer, head) : end;
    }
    }
}

static void delete(Editor *editor, Command command) {
    for (size_t i = editor->selection_count; i-- > 0;) {
        Selection *selection = &editor->selections[i];
        size_t target = selection->anchor;
        bool had_selection = target != selection->head;
        bool backspace = command == COMMAND_DELETE_LEFT || command == COMMAND_DELETE_WORD_LEFT;
        bool whole_pair = backspace && editor_in_empty_pair(editor);

        if (whole_pair) {
            target = selection->head - 1;
        } else if (!had_selection) {
            target = delete_target(editor, selection->head, command);
        }

        if (target == selection->head) {
            continue;
        }

        bool repeats = !had_selection && (command == COMMAND_DELETE_LEFT || command == COMMAND_DELETE_RIGHT);
        editor_checkpoint(editor, repeats ? EDIT_DELETE : EDIT_OTHER, selection->head);
        selection->anchor = target;
        editor_change(editor, selection_start(selection), selection_end(selection) + whole_pair, "", 0);
    }
}

static void tab(Editor *editor) {
    const Selection *selection = &editor->selections[0];
    Lines lines = selected_lines(editor, selection);

    if (lines.first != lines.last) {
        indent(editor);
        return;
    }

    if (editor->indent_with_tabs) {
        editor_insert(editor, "\t", 1, EDIT_TYPE);
        return;
    }

    static const char spaces[] = "                ";
    size_t width = (size_t)editor->tab_width;
    size_t column = walk_to_offset(editor->buffer, lines.first, selection_start(selection), editor->tab_width).column;
    editor_insert(editor, spaces, width - column % width, EDIT_TYPE);
}

void editor_run(Editor *editor, Command command, bool extend, size_t page) {
    if (command_moves(command)) {
        move(editor, command, extend, page);
        return;
    }

    if (editor->read_only && command_changes(command)) {
        return;
    }

    switch (command) {
    case COMMAND_DELETE_LEFT:
    case COMMAND_DELETE_RIGHT:
    case COMMAND_DELETE_WORD_LEFT:
    case COMMAND_DELETE_WORD_RIGHT:
    case COMMAND_DELETE_LINE_LEFT:
    case COMMAND_DELETE_LINE_RIGHT:
        delete(editor, command);
        return;
    case COMMAND_NEWLINE:
        newline(editor);
        return;
    case COMMAND_LINE_BELOW:
        open_line(editor, true);
        return;
    case COMMAND_LINE_ABOVE:
        open_line(editor, false);
        return;
    case COMMAND_TAB:
        tab(editor);
        return;
    case COMMAND_INDENT:
        indent(editor);
        return;
    case COMMAND_OUTDENT:
        outdent(editor);
        return;
    case COMMAND_DELETE_LINE:
        delete_lines(editor);
        return;
    case COMMAND_MOVE_LINE_UP:
        move_lines(editor, false);
        return;
    case COMMAND_MOVE_LINE_DOWN:
        move_lines(editor, true);
        return;
    case COMMAND_COPY_LINE_UP:
        copy_lines(editor, false);
        return;
    case COMMAND_COPY_LINE_DOWN:
        copy_lines(editor, true);
        return;
    case COMMAND_SELECT_ALL:
        editor_select(editor, 0, buffer_length(editor->buffer));
        return;
    case COMMAND_SELECT_LINE:
        select_line(editor);
        return;
    case COMMAND_UNDO:
        editor_undo(editor);
        return;
    case COMMAND_REDO:
        editor_redo(editor);
        return;
    case COMMAND_CUT:
        copy_text(editor, true);
        return;
    case COMMAND_COPY:
        copy_text(editor, false);
        return;
    case COMMAND_PASTE:
        paste_text(editor);
        return;
    default:
        return;
    }
}
