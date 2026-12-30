#include "clipboard.h"

#include "editor/text/allocate.h"
#include "lines.h"
#include "platform/platform.h"

#include <string.h>

static struct {
    char *text;
    size_t length;
} copied_line;

char *copy_range(const Buffer *buffer, size_t start, size_t end) {
    char *text = allocate(end - start);
    buffer_read(buffer, start, end - start, text);

    return text;
}

static void forget_copied_line(void) {
    free(copied_line.text);
    copied_line.text = NULL;
    copied_line.length = 0;
}

void copy_text(Editor *editor, bool cut) {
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

void paste_text(Editor *editor) {
    size_t length;
    char *text = platform_paste(&length);

    if (!text) {
        return;
    }

    Selection *selection = &editor->selections[0];
    bool same_line = copied_line.text && length == copied_line.length && memcmp(text, copied_line.text, length) == 0;
    size_t matched_length;
    char *matched = match_newlines(editor, text, length, &matched_length);
    free(text);

    if (same_line && selection->anchor == selection->head && !editor->single_line) {
        size_t head = selection->head;
        size_t start = buffer_line_start(editor->buffer, buffer_line_at(editor->buffer, head));
        editor_checkpoint(editor, EDIT_OTHER, 0);
        editor_change(editor, start, start, matched, matched_length);
        editor_select(editor, head + matched_length, head + matched_length);
        free(matched);
        return;
    }

    editor_insert(editor, matched, matched_length, EDIT_OTHER);
    free(matched);
}
