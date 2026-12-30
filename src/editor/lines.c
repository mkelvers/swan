#include "lines.h"

#include "cursor.h"
#include "editor/text/allocate.h"
#include "pairs.h"

#include <string.h>

#ifndef INDENT_BLOCK
#define INDENT_BLOCK ((size_t)16 * 1024)
#endif
#ifndef INDENT_GAP
// Longer text would take much more memory than the two pieces that copying it saves.
#define INDENT_GAP ((size_t)256)
#endif

typedef struct {
    size_t start;
    size_t removed;
    char *text;
    size_t length;
} IndentChange;

Lines selected_lines(const Editor *editor, const Selection *selection) {
    size_t start = selection_start(selection);
    size_t end = selection_end(selection);
    Lines lines = {buffer_line_at(editor->buffer, start), buffer_line_at(editor->buffer, end)};

    if (lines.last > lines.first && end == buffer_line_start(editor->buffer, lines.last)) {
        lines.last--;
    }

    return lines;
}

size_t line_limit(const Buffer *buffer, size_t line) {
    return line + 1 < buffer_line_count(buffer) ? buffer_line_start(buffer, line + 1) : buffer_length(buffer);
}

char *match_newlines(const Editor *editor, const char *text, size_t length, size_t *matched_length) {
    size_t newline_length = strlen(editor->newline);
    char *matched = allocate(length * 2);
    *matched_length = 0;

    for (size_t i = 0; i < length; i++) {
        bool pair = text[i] == '\r' && i + 1 < length && text[i + 1] == '\n';

        if (text[i] == '\n' || pair) {
            memcpy(matched + *matched_length, editor->newline, newline_length);
            *matched_length += newline_length;
            i += pair;
        } else {
            matched[(*matched_length)++] = text[i];
        }
    }

    return matched;
}

void delete_lines(Editor *editor) {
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

void move_lines(Editor *editor, bool down) {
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

void copy_lines(Editor *editor, bool down) {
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

void newline(Editor *editor) {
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

void open_line(Editor *editor, bool below) {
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

void select_line(Editor *editor) {
    Selection *selection = &editor->selections[0];
    size_t first = buffer_line_at(editor->buffer, selection_start(selection));
    size_t last = buffer_line_at(editor->buffer, selection_end(selection));
    editor_select(editor, buffer_line_start(editor->buffer, first), line_limit(editor->buffer, last));
}

static bool is_blank(const char *text, size_t length) {
    return length == 0 || text[0] == '\n' || (length > 1 && text[0] == '\r' && text[1] == '\n');
}

static size_t width_to_outdent(const char *text, size_t length, size_t tab_width) {
    size_t limit = length < tab_width ? length : tab_width;
    size_t width = 0;

    while (width < limit && text[width] == ' ') {
        width++;
    }

    return width < limit && text[width] == '\t' ? width + 1 : width;
}

static size_t moved(size_t offset, size_t start, size_t removed, size_t added) {
    if (offset <= start) {
        return offset;
    }

    return offset - start < removed ? start : offset - removed + added;
}

static void finish_change(Editor *editor, IndentChange *change) {
    if (change->removed + change->length > 0) {
        editor_change(editor, change->start, change->start + change->removed, change->text, change->length);
    }

    change->removed = 0;
    change->length = 0;
}

// Lines that are close to each other share a change, because each one takes time and leaves another piece of text.
static void change_indents(Editor *editor, size_t added) {
    enum { WIDEST = 16 };
    const Buffer *buffer = editor->buffer;
    Selection selection = editor->selections[0];
    Lines lines = selected_lines(editor, &selection);
    char *text = allocate(INDENT_BLOCK + WIDEST);
    IndentChange change = {.text = allocate((INDENT_BLOCK + 1) * (added + 1))};
    bool recorded = false;

    for (size_t line = lines.first; line <= lines.last; finish_change(editor, &change)) {
        size_t start = buffer_line_start(buffer, line);
        size_t length = buffer_read(buffer, start, INDENT_BLOCK + WIDEST, text);
        size_t searched = length < INDENT_BLOCK ? length : INDENT_BLOCK;
        size_t read = 0;
        const char *newline;

        do {
            bool skipped = lines.first < lines.last && is_blank(text + read, length - read);
            size_t inserted = skipped ? 0 : added;
            size_t removed = added > 0 ? 0 : width_to_outdent(text + read, length - read, (size_t)editor->tab_width);

            if (inserted + removed > 0) {
                size_t gap = start - change.start - change.length;

                if (!recorded) {
                    editor_checkpoint(editor, EDIT_OTHER, 0);
                    recorded = true;
                }

                if (change.removed + change.length == 0 || gap > INDENT_GAP) {
                    finish_change(editor, &change);
                    change.start = start;
                    gap = 0;
                }

                memcpy(change.text + change.length, text + read - gap, gap);
                memset(change.text + change.length + gap, editor->indent_with_tabs ? '\t' : ' ', inserted);
                change.removed += gap + removed;
                change.length += gap + inserted;
                selection.anchor = moved(selection.anchor, start, removed, inserted);
                selection.head = moved(selection.head, start, removed, inserted);
            }

            read += removed;
            newline = line < lines.last && read < searched ? memchr(text + read, '\n', searched - read) : NULL;
            size_t rest = newline ? (size_t)(newline + 1 - (text + read)) : 0;
            start += inserted + rest;
            read += rest;
            line++;
        } while (newline);
    }

    if (recorded) {
        editor_select(editor, selection.anchor, selection.head);
    }

    free(text);
    free(change.text);
}

void indent(Editor *editor) {
    change_indents(editor, editor->indent_with_tabs ? 1 : (size_t)editor->tab_width);
}

void outdent(Editor *editor) {
    change_indents(editor, 0);
}
