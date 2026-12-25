#include "commands.h"

#include "cursor.h"
#include "pairs.h"
#include "platform.h"
#include "text/allocate.h"
#include "text/walk.h"

#include <string.h>

typedef struct {
    size_t first;
    size_t last;
} Lines;

static char *copy_range(const Buffer *buffer, size_t start, size_t end) {
    char *text = allocate(end - start);
    buffer_read(buffer, start, end - start, text);

    return text;
}

// The lines a selection covers. Ending at the start of a line doesn't include it.
static Lines selected_lines(const Editor *editor, const Selection *selection) {
    size_t start = selection_start(selection);
    size_t end = selection_end(selection);
    Lines lines = {buffer_line_at(editor->buffer, start), buffer_line_at(editor->buffer, end)};

    if (lines.last > lines.first && end == buffer_line_start(editor->buffer, lines.last)) {
        lines.last--;
    }

    return lines;
}

// Where the line after `line` begins, or the end of the document.
static size_t line_limit(const Buffer *buffer, size_t line) {
    return line + 1 < buffer_line_count(buffer) ? buffer_line_start(buffer, line + 1) : buffer_length(buffer);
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

// Backspace inside indentation made of spaces removes one whole level.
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

static void newline(Editor *editor) {
    if (editor->single_line) {
        return;
    }

    const Selection *selection = &editor->selections[0];
    size_t start = selection_start(selection);
    size_t line = buffer_line_at(editor->buffer, start);
    size_t line_start = buffer_line_start(editor->buffer, line);
    size_t text = cursor_line_text(editor->buffer, line);
    size_t indent = (text < start ? text : start) - line_start;
    size_t width = (size_t)editor->tab_width;
    size_t newline_length = strlen(editor->newline);

    char *inserted = allocate((newline_length + indent) * 2 + width);
    memcpy(inserted, editor->newline, newline_length);
    size_t length = newline_length + buffer_read(editor->buffer, line_start, indent, inserted + newline_length);
    char before;
    bool opens = start > line_start && buffer_read(editor->buffer, start - 1, 1, &before) &&
                 (before == '{' || before == '[' || before == '(');

    if (opens && editor->indent_with_tabs) {
        inserted[length++] = '\t';
    } else if (opens) {
        memset(inserted + length, ' ', width);
        length += width;
    }

    // The closing bracket goes on a line of its own, below the cursor.
    char after;
    size_t below = 0;

    if (opens && buffer_read(editor->buffer, selection_end(selection), 1, &after) && after == pairs_closing(before)) {
        below = newline_length + indent;
        memcpy(inserted + length, inserted, below);
    }

    editor_insert(editor, inserted, length + below, EDIT_OTHER);
    size_t head = editor->selections[0].head - below;
    editor_select(editor, head, head);
    free(inserted);
}

static void indent(Editor *editor) {
    Selection *selection = &editor->selections[0];
    Lines lines = selected_lines(editor, selection);
    char spaces[16];
    size_t width = editor->indent_with_tabs ? 1 : (size_t)editor->tab_width;
    memset(spaces, editor->indent_with_tabs ? '\t' : ' ', sizeof spaces);
    editor_checkpoint(editor, EDIT_OTHER, 0);

    for (size_t line = lines.first; line <= lines.last; line++) {
        size_t start = buffer_line_start(editor->buffer, line);
        bool blank = start == buffer_line_end(editor->buffer, line);

        if (!blank || lines.first == lines.last) {
            editor_change(editor, start, start, spaces, width);
        }
    }
}

static void outdent(Editor *editor) {
    Lines lines = selected_lines(editor, &editor->selections[0]);
    bool recorded = false;

    for (size_t line = lines.first; line <= lines.last; line++) {
        size_t start = buffer_line_start(editor->buffer, line);
        size_t text = cursor_line_text(editor->buffer, line);
        size_t end = start;
        char byte;

        while (end < text && end - start < (size_t)editor->tab_width) {
            buffer_read(editor->buffer, end, 1, &byte);
            end++;

            if (byte == '\t') {
                break;
            }
        }

        if (end == start) {
            continue;
        }

        if (!recorded) {
            editor_checkpoint(editor, EDIT_OTHER, 0);
            recorded = true;
        }

        editor_change(editor, start, end, "", 0);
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

static void delete_lines(Editor *editor) {
    const Buffer *buffer = editor->buffer;
    Lines lines = selected_lines(editor, &editor->selections[0]);
    size_t start = buffer_line_start(buffer, lines.first);
    size_t end = line_limit(buffer, lines.last);

    // The last line has no newline of its own, so take the one before it.
    if (lines.last + 1 == buffer_line_count(buffer) && lines.first > 0) {
        start = buffer_line_end(buffer, lines.first - 1);
    }

    if (start == end) {
        return;
    }

    editor_checkpoint(editor, EDIT_OTHER, 0);
    editor_change(editor, start, end, "", 0);
    size_t line = buffer_line_at(buffer, start);
    size_t head = buffer_line_start(buffer, line);
    editor_select(editor, head, head);
}

static void move_lines(Editor *editor, bool down) {
    const Buffer *buffer = editor->buffer;
    Selection *selection = &editor->selections[0];
    Lines lines = selected_lines(editor, selection);
    bool at_edge = down ? lines.last + 1 >= buffer_line_count(buffer) : lines.first == 0;

    if (at_edge) {
        return;
    }

    // Swap the block with its neighbour, keeping the newline between them.
    size_t upper = down ? lines.first : lines.first - 1;
    size_t middle = down ? lines.last : lines.first - 1;
    size_t lower = down ? lines.last + 1 : lines.last;
    size_t start = buffer_line_start(buffer, upper);
    size_t first_end = buffer_line_end(buffer, middle);
    size_t second_start = buffer_line_start(buffer, middle + 1);
    size_t end = buffer_line_end(buffer, lower);
    size_t second = end - second_start;
    size_t separator = second_start - first_end;

    char *swapped = allocate(end - start);
    buffer_read(buffer, second_start, second, swapped);
    buffer_read(buffer, first_end, separator, swapped + second);
    buffer_read(buffer, start, first_end - start, swapped + second + separator);

    size_t block = buffer_line_start(buffer, lines.first);
    size_t destination = down ? start + second + separator : start;
    size_t limit = destination + (down ? first_end - start : second);
    size_t anchor = selection->anchor - block + destination;
    size_t head = selection->head - block + destination;
    editor_checkpoint(editor, EDIT_OTHER, 0);
    editor_change(editor, start, end, swapped, end - start);
    editor_select(editor, anchor < limit ? anchor : limit, head < limit ? head : limit);
    free(swapped);
}

static void copy_lines(Editor *editor, bool down) {
    const Buffer *buffer = editor->buffer;
    Selection selection = editor->selections[0];
    Lines lines = selected_lines(editor, &selection);
    size_t start = buffer_line_start(buffer, lines.first);
    size_t end = buffer_line_end(buffer, lines.last);
    size_t newline_length = strlen(editor->newline);
    size_t length = end - start + newline_length;

    char *copy = allocate(length);
    memcpy(copy, editor->newline, newline_length);
    buffer_read(buffer, start, end - start, copy + newline_length);
    editor_checkpoint(editor, EDIT_OTHER, 0);
    editor_change(editor, end, end, copy, length);
    size_t shift = down ? length : 0;
    editor_select(editor, selection.anchor + shift, selection.head + shift);
    free(copy);
}

static void open_line(Editor *editor, bool below) {
    if (editor->single_line) {
        return;
    }

    size_t line = buffer_line_at(editor->buffer, editor->selections[0].head);

    if (below) {
        size_t end = buffer_line_end(editor->buffer, line);
        editor_select(editor, end, end);
        newline(editor);
        return;
    }

    size_t start = buffer_line_start(editor->buffer, line);
    size_t indent_length = cursor_line_text(editor->buffer, line) - start;
    size_t newline_length = strlen(editor->newline);
    char *inserted = allocate(indent_length + newline_length);
    buffer_read(editor->buffer, start, indent_length, inserted);
    memcpy(inserted + indent_length, editor->newline, newline_length);
    editor_checkpoint(editor, EDIT_OTHER, 0);
    editor_change(editor, start, start, inserted, indent_length + newline_length);
    editor_select(editor, start + indent_length, start + indent_length);
    free(inserted);
}

// Set while the clipboard holds a whole line copied without a selection, which
// pastes above the cursor's line instead of into it.
static struct {
    char *text;
    size_t length;
} copied_line;

static void forget_copied_line(void) {
    free(copied_line.text);
    copied_line.text = NULL;
    copied_line.length = 0;
}

static void copy(Editor *editor, bool cut) {
    const Buffer *buffer = editor->buffer;
    Selection *selection = &editor->selections[0];
    size_t start = selection_start(selection);
    size_t end = selection_end(selection);
    bool whole_line = start == end;

    if (whole_line && editor->single_line) {
        return;
    }

    forget_copied_line();

    if (whole_line) {
        size_t line = buffer_line_at(buffer, start);
        size_t newline_length = strlen(editor->newline);
        start = buffer_line_start(buffer, line);
        size_t length = buffer_line_end(buffer, line) - start;
        copied_line.text = allocate(length + newline_length);
        copied_line.length = length + newline_length;
        buffer_read(buffer, start, length, copied_line.text);
        memcpy(copied_line.text + length, editor->newline, newline_length);
        platform_copy(copied_line.text, copied_line.length);
    } else {
        char *text = copy_range(buffer, start, end);
        platform_copy(text, end - start);
        free(text);
    }

    if (cut && whole_line) {
        delete_lines(editor);
    } else if (cut) {
        editor_insert(editor, "", 0, EDIT_OTHER);
    }
}

static void paste(Editor *editor) {
    size_t length;
    char *text = platform_paste(&length);

    if (!text) {
        return;
    }

    Selection *selection = &editor->selections[0];
    bool same_line = copied_line.text && length == copied_line.length && memcmp(text, copied_line.text, length) == 0;

    if (same_line && selection->anchor == selection->head && !editor->single_line) {
        size_t head = selection->head;
        size_t start = buffer_line_start(editor->buffer, buffer_line_at(editor->buffer, head));
        editor_checkpoint(editor, EDIT_OTHER, 0);
        editor_change(editor, start, start, text, length);
        editor_select(editor, head + length, head + length);
        free(text);
        return;
    }

    // Pasted text takes on the document's line endings.
    size_t newline_length = strlen(editor->newline);
    char *converted = allocate(length * 2);
    size_t converted_length = 0;

    for (size_t i = 0; i < length; i++) {
        bool pair = text[i] == '\r' && i + 1 < length && text[i + 1] == '\n';

        if (text[i] == '\n' || pair) {
            memcpy(converted + converted_length, editor->newline, newline_length);
            converted_length += newline_length;
            i += pair;
        } else {
            converted[converted_length++] = text[i];
        }
    }

    editor_insert(editor, converted, converted_length, EDIT_OTHER);
    free(converted);
    free(text);
}

static void select_line(Editor *editor) {
    Selection *selection = &editor->selections[0];
    size_t first = buffer_line_at(editor->buffer, selection_start(selection));
    size_t last = buffer_line_at(editor->buffer, selection_end(selection));
    editor_select(editor, buffer_line_start(editor->buffer, first), line_limit(editor->buffer, last));
}

void editor_run(Editor *editor, Command command, bool extend, size_t page) {
    if (command_moves(command)) {
        move(editor, command, extend, page);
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
        copy(editor, true);
        return;
    case COMMAND_COPY:
        copy(editor, false);
        return;
    case COMMAND_PASTE:
        paste(editor);
        return;
    default:
        return;
    }
}
