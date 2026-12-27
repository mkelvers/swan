#include "old_lines.h"

#include "editor/text/allocate.h"
#include "marking.h"
#include "tabs.h"
#include "typing.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

// Wider than the bars, and up to the line numbers.
#define BAR_ROOM 14
// The mark for lines that are gone is thin.
#define MARK_ROOM 6

struct OldLines {
    OpenChange shown;
    Buffer *text;
    uint64_t version; // Of the marks that it was last matched with.
};

static OldLines *current(void) {
    return current_tab() ? current_tab()->old_lines : NULL;
}

// What is in the window stays there, unless it is one of the old lines.
static void set_gap(size_t line, size_t rows) {
    View *view = &app.left.view;
    double line_height = (double)view->font.line_height;
    double gap = (double)view->gap_line * line_height;

    if (view->gap_rows != rows) {
        view->scroll_y -= fmax(0, fmin(view->scroll_y - gap, (double)view->gap_rows * line_height));
        view->scroll_y += view->scroll_y > (double)line * line_height ? (double)rows * line_height : 0;
    }

    view->gap_line = line;
    view->gap_rows = rows;
    scroll_by(view, &app.left.editor, 0, 0);
}

void old_lines_free(OldLines *old) {
    if (old) {
        syntax_close(old->shown.syntax);
        buffer_free(old->text);
        free(old);
    }
}

static void close_old_lines(void) {
    if (current()) {
        old_lines_free(current());
        current_tab()->old_lines = NULL;
        set_gap(0, 0);
        platform_redraw();
    }
}

static bool touch(size_t start, size_t count, size_t other, size_t other_count) {
    return start <= other + other_count && other <= start + count;
}

static void follow_change(const Marks *marks) {
    OldLines *old = current();

    if (!old || !marks->ready || old->version == marks->version) {
        return;
    }

    old->version = marks->version;
    const LineChange *was = &old->shown.change;
    Change change;
    bool committed = !marks->old || buffer_difference(old->text, marks->old, &change);

    for (size_t i = 0; marks->old && i < marks->count; i++) {
        const LineChange *now = &marks->list[i];

        // Only the old text keeps its line numbers while someone types, and only the new one while someone commits.
        if (committed ? touch(now->start, now->count, was->start, was->count)
                      : touch(now->old_start, now->old_count, was->old_start, was->old_count)) {
            old->shown.change = *now;

            if (committed) {
                buffer_free(old->text);
                old->text = buffer_copy(marks->old);
                old->shown.text = old->text;
                syntax_update(old->shown.syntax, old->text);
            }

            set_gap(now->start, now->old_count);
            return;
        }
    }

    close_old_lines();
}

void prepare_changes(DrawOptions *options) {
    Marks marks = visible_marks();
    follow_change(&marks);
    options->changes = marks.list;
    options->change_count = marks.count;
    options->open_change = current() ? &current()->shown : NULL;
}

static const LineChange *change_at(const Marks *marks, float x, float y) {
    const View *view = &app.left.view;
    x -= app.left.x;
    y -= app.left.y;

    if (current_listing() || x < 0 || x >= BAR_ROOM || y < 0) {
        return NULL;
    }

    for (size_t i = 0; i < marks->count; i++) {
        const LineChange *change = &marks->list[i];
        bool open = current() && current()->shown.change.start == change->start;
        float top = view_line_top(view, change->start);
        float bottom = view_line_top(view, change->start + change->count);
        top -= open ? (float)view->gap_rows * view->font.line_height : 0;
        float room = top == bottom ? MARK_ROOM : 0;

        if (y >= top - room && y < bottom + room) {
            return change;
        }
    }

    return NULL;
}

bool over_change(float x, float y) {
    Marks marks = visible_marks();

    return change_at(&marks, x, y);
}

static size_t line_of(const LineChange *change) {
    size_t last = buffer_line_count(app.left.editor.buffer) - 1;

    return change->start < last ? change->start : last;
}

void click_change(float x, float y) {
    Marks marks = visible_marks();
    const LineChange *change = change_at(&marks, x, y);

    if (!change || !marks.old) {
        return;
    }

    bool closes = current() && current()->shown.change.start == change->start;
    close_old_lines();

    if (closes) {
        return;
    }

    OldLines *old = allocate(sizeof *old);
    current_tab()->old_lines = old;
    old->version = marks.version;
    old->text = buffer_copy(marks.old);
    old->shown = (OpenChange){*change, old->text, syntax_open(app.left.path, old->text), false};
    set_gap(change->start, change->old_count);
    size_t start = buffer_line_start(app.left.editor.buffer, line_of(change));
    editor_select(&app.left.editor, start, start);
    // Of a long change, the beginning may be out of sight.
    View *view = &app.left.view;
    view->scroll_y = fmin(view->scroll_y, (double)change->start * (double)view->font.line_height);
    refresh(app.left.editor.revision);
}

static char *copy_lines(const Buffer *text, const LineChange *change, bool to_end, const char *newline,
                        size_t *length) {
    size_t break_length = strlen(newline);
    size_t start = change->old_count > 0 ? buffer_line_start(text, change->old_start) : 0;
    size_t end = change->old_count > 0 ? buffer_line_end(text, change->old_start + change->old_count - 1) : 0;
    char *lines = allocate(end - start + (change->old_count + 1) * break_length);
    *length = 0;

    for (size_t i = 0; i < change->old_count; i++) {
        size_t line = change->old_start + i;
        size_t from = buffer_line_start(text, line);
        size_t size = buffer_line_end(text, line) - from;
        buffer_read(text, from, size, lines + *length);
        *length += size;

        // The last line of the old text may not have had one.
        if (!to_end || line + 1 < buffer_line_count(text)) {
            memcpy(lines + *length, newline, break_length);
            *length += break_length;
        }
    }

    return lines;
}

static void restore(const Buffer *text, const LineChange *change) {
    Editor *editor = &app.left.editor;
    const Buffer *now = editor->buffer;
    size_t count = buffer_line_count(now);
    size_t last = change->start + change->count;
    size_t start = change->start < count ? buffer_line_start(now, change->start) : buffer_length(now);
    size_t end = last < count ? buffer_line_start(now, last) : buffer_length(now);
    bool to_end = end == buffer_length(now);
    bool ends_with_break = buffer_line_start(text, buffer_line_count(text) - 1) == buffer_length(text);

    // The break before lines at the end came with them.
    if (to_end && change->old_count == 0 && change->start > 0 && change->start < count && !ends_with_break) {
        start = buffer_line_end(now, change->start - 1);
    }

    size_t length;
    char *lines = copy_lines(text, change, to_end, editor->newline, &length);
    bool after_break = change->start < count;

    // Without a break at its end, the last line needs one before another can come after it.
    if (!after_break && length > 0) {
        editor_change(editor, start, start, editor->newline, strlen(editor->newline));
        start = end = buffer_length(editor->buffer);
    }

    editor_change(editor, start, end, lines, length);
    free(lines);
}

// As one edit. Those that aren't wanted have been left out of the list.
static void restore_all(const Buffer *text, const LineChange *list, size_t count) {
    Editor *editor = &app.left.editor;

    if (count == 0) {
        return;
    }

    uint64_t before = editor->revision;
    size_t top = line_of(&list[0]);
    editor_checkpoint(editor, EDIT_OTHER, 0);

    // From the end, so that the others keep their places.
    for (size_t i = count; i-- > 0;) {
        restore(text, &list[i]);
    }

    close_old_lines();
    size_t last = buffer_line_count(editor->buffer) - 1;
    size_t cursor = buffer_line_start(editor->buffer, top < last ? top : last);
    editor_select(editor, cursor, cursor);
    scroll_to_cursor(&app.left.view, editor, REVEAL_NEAREST);
    refresh(before);
}

void restore_changes(void) {
    const Editor *editor = &app.left.editor;
    const Buffer *text = current_tab() && !editor->read_only ? visible_marks().old : NULL;

    if (!text) {
        return;
    }

    size_t count;
    LineChange *list = compare_with(text, &count);
    size_t start = selection_start(&editor->selections[0]);
    size_t end = selection_end(&editor->selections[0]);
    size_t first = buffer_line_at(editor->buffer, start);
    size_t last = buffer_line_at(editor->buffer, end);
    // Selecting whole lines ends at the start of the next one.
    last -= last > first && end < buffer_length(editor->buffer) && buffer_line_start(editor->buffer, last) == end;
    size_t kept = 0;

    for (size_t i = 0; i < count; i++) {
        size_t from = line_of(&list[i]);
        size_t to = from + (list[i].count > 0 ? list[i].count - 1 : 0);

        if (from <= last && to >= first) {
            list[kept++] = list[i];
        }
    }

    restore_all(text, list, kept);
    free(list);
}

bool over_restore(float x, float y) {
    return current() && inside(restore_button(&app.left.view, &current()->shown.change), x - app.left.x, y - app.left.y) &&
           y >= app.left.y;
}

void point_at_restore(bool pointed) {
    OldLines *old = current();

    if (old && old->shown.pointed != pointed) {
        old->shown.pointed = pointed;
        platform_redraw();
    }
}

void click_restore(void) {
    const OldLines *old = current();
    const LineChange *was = &old->shown.change;
    size_t count;
    LineChange *list = compare_with(old->text, &count);
    size_t kept = 0;

    for (size_t i = 0; i < count; i++) {
        if (touch(list[i].old_start, list[i].old_count, was->old_start, was->old_count)) {
            list[kept++] = list[i];
        }
    }

    // Closing the change frees its text.
    Buffer *text = buffer_copy(old->text);
    restore_all(text, list, kept);
    buffer_free(text);
    free(list);
}
