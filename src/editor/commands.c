#include "commands.h"

#include "clipboard.h"
#include "cursor.h"
#include "editor/text/walk.h"
#include "lines.h"

#include <string.h>

static const char *const names[COMMAND_COUNT] = {
    [COMMAND_LEFT] = "cursor: left",
    [COMMAND_RIGHT] = "cursor: right",
    [COMMAND_UP] = "cursor: up",
    [COMMAND_DOWN] = "cursor: down",
    [COMMAND_WORD_LEFT] = "cursor: word left",
    [COMMAND_WORD_RIGHT] = "cursor: word right",
    [COMMAND_LINE_START] = "cursor: line start",
    [COMMAND_LINE_END] = "cursor: line end",
    [COMMAND_PAGE_UP] = "cursor: page up",
    [COMMAND_PAGE_DOWN] = "cursor: page down",
    [COMMAND_DOCUMENT_START] = "cursor: document start",
    [COMMAND_DOCUMENT_END] = "cursor: document end",
    [COMMAND_NEWLINE] = "edit: new line",
    [COMMAND_LINE_BELOW] = "edit: new line below",
    [COMMAND_LINE_ABOVE] = "edit: new line above",
    [COMMAND_TAB] = "edit: tab",
    [COMMAND_INDENT] = "edit: indent",
    [COMMAND_OUTDENT] = "edit: outdent",
    [COMMAND_DELETE_LEFT] = "edit: delete left",
    [COMMAND_DELETE_RIGHT] = "edit: delete right",
    [COMMAND_DELETE_WORD_LEFT] = "edit: delete word left",
    [COMMAND_DELETE_WORD_RIGHT] = "edit: delete word right",
    [COMMAND_DELETE_LINE_LEFT] = "edit: delete to line start",
    [COMMAND_DELETE_LINE_RIGHT] = "edit: delete to line end",
    [COMMAND_DELETE_LINE] = "edit: delete line",
    [COMMAND_MOVE_LINE_UP] = "edit: move line up",
    [COMMAND_MOVE_LINE_DOWN] = "edit: move line down",
    [COMMAND_COPY_LINE_UP] = "edit: copy line up",
    [COMMAND_COPY_LINE_DOWN] = "edit: copy line down",
    [COMMAND_SELECT_ALL] = "edit: select all",
    [COMMAND_SELECT_LINE] = "edit: select line",
    [COMMAND_UNDO] = "edit: undo",
    [COMMAND_REDO] = "edit: redo",
    [COMMAND_CUT] = "edit: cut",
    [COMMAND_COPY] = "edit: copy",
    [COMMAND_PASTE] = "edit: paste",
    [COMMAND_NEW] = "file: new",
    [COMMAND_OPEN] = "file: open",
    [COMMAND_SAVE] = "file: save",
    [COMMAND_SAVE_AS] = "file: save as",
    [COMMAND_FIRST_TAB] = "tab: show 1",
    [COMMAND_FIRST_TAB + 1] = "tab: show 2",
    [COMMAND_FIRST_TAB + 2] = "tab: show 3",
    [COMMAND_FIRST_TAB + 3] = "tab: show 4",
    [COMMAND_FIRST_TAB + 4] = "tab: show 5",
    [COMMAND_FIRST_TAB + 5] = "tab: show 6",
    [COMMAND_FIRST_TAB + 6] = "tab: show 7",
    [COMMAND_FIRST_TAB + 7] = "tab: show 8",
    [COMMAND_FIRST_TAB + 8] = "tab: show 9",
    [COMMAND_FIND] = "find: in file",
    [COMMAND_FIND_NEXT] = "find: next",
    [COMMAND_FIND_PREVIOUS] = "find: previous",
    [COMMAND_CANCEL] = "view: close popup",
    [COMMAND_PANEL] = "view: show command panel",
    [COMMAND_SIDEBAR] = "sidebar: focus",
    [COMMAND_SUGGEST] = "language: show suggestions",
    [COMMAND_DESCRIBE] = "language: show information",
    [COMMAND_DEFINE] = "go: to definition",
    [COMMAND_GO_BACK] = "go: back",
    [COMMAND_NEXT_PROBLEM] = "go: to next problem",
    [COMMAND_PREVIOUS_PROBLEM] = "go: to previous problem",
    [COMMAND_ZOOM_IN] = "view: zoom in",
    [COMMAND_ZOOM_OUT] = "view: zoom out",
    [COMMAND_ZOOM_RESET] = "view: reset zoom",
};

const char *command_name(Command command) {
    return names[command];
}

Command command_named(const char *name) {
    for (int i = COMMAND_NONE + 1; i < COMMAND_COUNT; i++) {
        if (strcmp(names[i], name) == 0) {
            return (Command)i;
        }
    }

    return COMMAND_NONE;
}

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
