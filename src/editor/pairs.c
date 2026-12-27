#include "pairs.h"

#include "editor/text/walk.h"

#include <string.h>

char pairs_closing(char open) {
    switch (open) {
    case '(':
        return ')';
    case '[':
        return ']';
    case '{':
        return '}';
    case '"':
    case '\'':
    case '`':
        return open;
    default:
        return 0;
    }
}

static bool is_quote(char byte) {
    return pairs_closing(byte) == byte && byte;
}

static bool may_close(const Buffer *buffer, size_t head, char open) {
    // Otherwise apostrophes would get a partner.
    if (is_quote(open) && head > 0 && walk_is_word(buffer, head - 1)) {
        return false;
    }

    char before[2];

    // Python and Markdown have marks of three, which begin with what looks like a pair.
    if (is_quote(open) && head > 1 && buffer_read(buffer, head - 2, 2, before) == 2 && before[0] == open &&
        before[1] == open) {
        return false;
    }

    char after;

    if (buffer_read(buffer, head, 1, &after) == 0) {
        return true;
    }

    return after && (strchr(" \t\r\n;:.,=}])>", after) || (is_quote(after) && !is_quote(open)));
}

static bool steps_over(const Editor *editor, char typed) {
    size_t head = editor->selections[0].head;
    char around[2];

    if (!editor_at_pair_end(editor) || buffer_read(editor->buffer, head - 1, 2, around) < 2) {
        return false;
    }

    // A quote after a backslash is part of the text.
    return around[1] == typed && !(is_quote(typed) && around[0] == '\\');
}

static bool may_wrap(const Buffer *buffer, size_t start, size_t end, char open) {
    char byte;

    if (is_quote(open) && end - start == 1 && buffer_read(buffer, start, 1, &byte) && is_quote(byte)) {
        return false;
    }

    while (start < end && buffer_read(buffer, start, 1, &byte)) {
        if (!byte || !strchr(" \t\r\n", byte)) {
            return true;
        }

        start++;
    }

    return false;
}

static void wrap(Editor *editor, char open, char close) {
    Selection selection = editor->selections[0];
    size_t start = selection_start(&selection);
    size_t end = selection_end(&selection);
    editor_checkpoint(editor, EDIT_OTHER, 0);
    editor_change(editor, end, end, &close, 1);
    editor_change(editor, start, start, &open, 1);
    editor_select(editor, selection.anchor + 1, selection.head + 1);
}

void pairs_type(Editor *editor, const char *text, size_t length, bool may_add) {
    Selection *selection = &editor->selections[0];
    size_t head = selection->head;
    char typed = length == 1 ? text[0] : 0;

    if (steps_over(editor, typed)) {
        EditKind last_edit = editor->last_edit;
        editor_select(editor, head + 1, head + 1);

        // Typing on belongs to the same undo step.
        if (last_edit == EDIT_TYPE) {
            editor->last_edit = EDIT_TYPE;
            editor->last_edit_end = head + 1;
        }

        return;
    }

    char close = pairs_closing(typed);

    if (close && may_wrap(editor->buffer, selection_start(selection), selection_end(selection), typed)) {
        wrap(editor, typed, close);
        return;
    }

    if (!close || !may_add || selection->anchor != head || !may_close(editor->buffer, head, typed)) {
        editor_insert(editor, text, length, EDIT_TYPE);
        return;
    }

    // A pair begins its own undo step, so undo takes back both sides at once.
    char pair[] = {typed, close};
    editor->last_edit = EDIT_NONE;
    editor_checkpoint(editor, EDIT_TYPE, head);
    editor_change(editor, head, head, pair, 2);
    *selection = (Selection){head + 1, head + 1, NO_GOAL};
    editor->last_edit_end = head + 1;
    editor_add_pair(editor);
}
