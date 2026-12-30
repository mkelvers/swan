#include "editor.h"

#include "editor/text/allocate.h"

#include <string.h>

static uint64_t next_revision(void) {
    static uint64_t revision;

    return ++revision;
}

void editor_detect_style(Editor *editor) {
    const Buffer *buffer = editor->buffer;
    size_t lines = buffer_line_count(buffer);
    size_t smallest = 0;
    editor->newline = "\n";
    editor->tab_width = 4;
    editor->indent_with_tabs = false;

    if (lines > 1 && buffer_line_start(buffer, 1) - buffer_line_end(buffer, 0) == 2) {
        editor->newline = "\r\n";
    }

    for (size_t line = 0; line < lines && line < 1000; line++) {
        char start[9];
        size_t length = buffer_read(buffer, buffer_line_start(buffer, line), sizeof start, start);

        if (length > 0 && start[0] == '\t') {
            editor->indent_with_tabs = true;
            return;
        }

        size_t spaces = 0;

        while (spaces < length && start[spaces] == ' ') {
            spaces++;
        }

        bool indented = spaces >= 2 && spaces <= 8 && spaces < length && start[spaces] != '\n' && start[spaces] != '\r';

        if (indented && (smallest == 0 || spaces < smallest)) {
            smallest = spaces;
        }
    }

    if (smallest) {
        editor->tab_width = (int)smallest;
    }
}

void editor_open(Editor *editor, char *bytes, size_t length) {
    editor_open_buffer(editor, buffer_new(bytes, length));
}

void editor_open_buffer(Editor *editor, Buffer *text) {
    *editor = (Editor){
        .buffer = text,
        .selections = {{0, 0, NO_GOAL}},
        .selection_count = 1,
        .revision = next_revision(),
    };
    editor_detect_style(editor);
}

void editor_close(Editor *editor) {
    history_clear(&editor->history);
    buffer_free(editor->buffer);
    free(editor->composition.text);
    free(editor->pairs);
    *editor = (Editor){0};
}

size_t selection_start(const Selection *selection) {
    return selection->anchor < selection->head ? selection->anchor : selection->head;
}

size_t selection_end(const Selection *selection) {
    return selection->anchor > selection->head ? selection->anchor : selection->head;
}

static void leave_pairs(Editor *editor, size_t start, size_t end) {
    size_t length = buffer_length(editor->buffer);

    while (editor->pair_count > 0) {
        Pair pair = editor->pairs[editor->pair_count - 1];

        // The other pairs are all around this one.
        if (start > pair.open && end + pair.close <= length) {
            return;
        }

        editor->pair_count--;
    }
}

void editor_moved(Editor *editor) {
    const Selection *selection = &editor->selections[0];
    leave_pairs(editor, selection_start(selection), selection_end(selection));
    editor->last_edit = EDIT_NONE;
}

void editor_select(Editor *editor, size_t anchor, size_t head) {
    editor->selections[0] = (Selection){anchor, head, NO_GOAL};
    editor->selection_count = 1;
    editor_moved(editor);
}

static Moment current_moment(const Editor *editor) {
    const Selection *selection = &editor->selections[0];

    return (Moment){
        .text = buffer_copy(editor->buffer),
        .anchor = selection->anchor,
        .head = selection->head,
        .revision = editor->revision,
        .newline = editor->newline,
        .tab_width = editor->tab_width,
        .indent_with_tabs = editor->indent_with_tabs,
    };
}

void editor_checkpoint(Editor *editor, EditKind kind, size_t offset) {
    bool repeats = kind == editor->last_edit && kind != EDIT_OTHER && offset == editor->last_edit_end;

    if (!repeats) {
        history_record(&editor->history, current_moment(editor));
    }

    editor->last_edit = kind;
}

static size_t shifted(size_t offset, size_t start, size_t end, size_t length) {
    if (offset <= start) {
        return offset;
    }

    return offset >= end ? offset - (end - start) + length : start + length;
}

void editor_change(Editor *editor, size_t start, size_t end, const char *text, size_t length) {
    leave_pairs(editor, start, end);

    // Pairs are only followed within a line.
    if (length > 0 && memchr(text, '\n', length)) {
        editor->pair_count = 0;
    }

    buffer_replace(editor->buffer, start, end, text, length);
    editor->revision = next_revision();
    editor->last_edit_end = start + length;

    for (size_t i = 0; i < editor->selection_count; i++) {
        Selection *selection = &editor->selections[i];
        selection->anchor = shifted(selection->anchor, start, end, length);
        selection->head = shifted(selection->head, start, end, length);
        selection->goal = NO_GOAL;
    }
}

void editor_insert(Editor *editor, const char *text, size_t length, EditKind kind) {
    if (editor->read_only) {
        return;
    }

    char *line = NULL;

    if (editor->single_line) {
        line = allocate(length);
        size_t kept = 0;

        for (size_t i = 0; i < length; i++) {
            if (text[i] != '\n' && text[i] != '\r') {
                line[kept++] = text[i];
            }
        }

        text = line;
        length = kept;
    }

    // Each word becomes its own undo step.
    char before = ' ';
    size_t start = selection_start(&editor->selections[0]);
    bool word_begins = length > 0 && text[0] != ' ' && start > 0 &&
                       buffer_read(editor->buffer, start - 1, 1, &before) && (before == ' ' || before == '\n');

    if (kind == EDIT_TYPE && word_begins) {
        editor->last_edit = EDIT_NONE;
    }

    editor_checkpoint(editor, kind, start);

    for (size_t i = editor->selection_count; i-- > 0;) {
        size_t from = selection_start(&editor->selections[i]);
        editor_change(editor, from, selection_end(&editor->selections[i]), text, length);
        editor->selections[i] = (Selection){from + length, from + length, NO_GOAL};
    }

    free(line);
}

void editor_add_pair(Editor *editor) {
    if (editor->pair_count == editor->pair_capacity) {
        editor->pair_capacity = editor->pair_capacity ? editor->pair_capacity * 2 : 8;
        editor->pairs = reallocate(editor->pairs, editor->pair_capacity * sizeof *editor->pairs);
    }

    size_t head = editor->selections[0].head;
    editor->pairs[editor->pair_count++] = (Pair){head - 1, buffer_length(editor->buffer) - head};
}

bool editor_at_pair_end(const Editor *editor) {
    const Selection *selection = &editor->selections[0];

    return editor->pair_count > 0 && selection->anchor == selection->head &&
           selection->head + editor->pairs[editor->pair_count - 1].close == buffer_length(editor->buffer);
}

bool editor_in_empty_pair(const Editor *editor) {
    return editor_at_pair_end(editor) &&
           editor->selections[0].head == editor->pairs[editor->pair_count - 1].open + 1;
}

static void go_to(Editor *editor, Moment moment) {
    buffer_restore(editor->buffer, moment.text);
    buffer_free(moment.text);
    editor_select(editor, moment.anchor, moment.head);
    editor->revision = moment.revision;
    editor->newline = moment.newline;
    editor->tab_width = moment.tab_width;
    editor->indent_with_tabs = moment.indent_with_tabs;
}

void editor_undo(Editor *editor) {
    Moment now = current_moment(editor);
    Moment moment;

    if (history_undo(&editor->history, now, &moment)) {
        go_to(editor, moment);
    } else {
        buffer_free(now.text);
    }
}

void editor_redo(Editor *editor) {
    Moment now = current_moment(editor);
    Moment moment;

    if (history_redo(&editor->history, now, &moment)) {
        go_to(editor, moment);
    } else {
        buffer_free(now.text);
    }
}

void editor_compose(Editor *editor, const char *text, size_t length, size_t cursor) {
    if (editor->read_only) {
        return;
    }

    Selection *selection = &editor->selections[0];

    if (length > 0 && selection->anchor != selection->head) {
        editor_insert(editor, "", 0, EDIT_OTHER);
    }

    char *copy = NULL;

    if (length > 0) {
        copy = allocate(length);
        memcpy(copy, text, length);
    }

    free(editor->composition.text);
    editor->composition = (Composition){copy, length, cursor < length ? cursor : length};
}
