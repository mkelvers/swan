#include "suggesting.h"

#include "editor/lines.h"
#include "editor/pairs.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "information.h"
#include "sides.h"
#include "view/scroll.h"
#include "view/suggestion_list.h"

#include <string.h>

static struct {
    bool open; // Also while the first answer is on its way.
    size_t start;
    SuggestionList list;
} suggest;

void close_suggestions(void) {
    if (suggest.open) {
        suggest.open = false;
        suggestions_clear(&suggest.list);
        server_forget_suggestions(app.server);
        platform_redraw();
    }
}

static size_t word_start(size_t offset) {
    const Buffer *buffer = app.left.editor.buffer;

    while (offset > 0 && walk_is_word(buffer, walk_previous(buffer, offset))) {
        offset = walk_previous(buffer, offset);
    }

    return offset;
}

static void filter_suggestions(void) {
    size_t count;
    bool incomplete;
    const Suggestion *suggestions = server_suggestions(app.server, &count, &incomplete);
    size_t length = app.left.editor.selections[0].head - suggest.start;
    char *typed = allocate(length);
    length = buffer_read(app.left.editor.buffer, suggest.start, length, typed);
    Box word = view_character(&app.left.view, &app.left.editor, suggest.start);
    suggestions_filter(&suggest.list, suggestions, count, typed, length, suggestion_rows(&app.left.view, word));
    free(typed);
    platform_redraw();
}

static void suggestions_arrived(void) {
    if (!suggest.open) {
        return;
    }

    filter_suggestions();

    if (suggest.list.count == 0) {
        close_suggestions();
    } else {
        close_popup();
    }
}

void ask_for_suggestions(char trigger) {
    size_t head = app.left.editor.selections[0].head;
    suggest.start = word_start(head);

    if (server_suggest(app.server, head, trigger, suggestions_arrived)) {
        suggest.open = true;
    } else {
        close_suggestions();
    }
}

static bool in_code(size_t offset) {
    Kind kind = syntax_kind_at(app.left.syntax, offset);

    return kind != KIND_COMMENT && kind != KIND_STRING;
}

void suggest_after_typing(const char *text, size_t length) {
    const Buffer *buffer = app.left.editor.buffer;
    size_t head = app.left.editor.selections[0].head;

    if (length == 1 && server_triggers(app.server, *text)) {
        close_suggestions();
        ask_for_suggestions(*text);
        return;
    }

    if (head == 0 || !walk_is_word(buffer, walk_previous(buffer, head))) {
        close_suggestions();
        return;
    }

    char first;
    size_t start = word_start(head);
    bool number = buffer_read(buffer, start, 1, &first) && first >= '0' && first <= '9';
    size_t count;
    bool incomplete;
    server_suggestions(app.server, &count, &incomplete);

    if (suggest.open && count > 0 && start == suggest.start) {
        filter_suggestions();

        if (incomplete || suggest.list.count == 0) {
            ask_for_suggestions(0);
        }
    } else if (suggest.open || (!number && in_code(head - 1))) {
        ask_for_suggestions(0);
    }
}

void suggest_after_deleting(void) {
    if (!suggest.open) {
        return;
    }

    if (app.left.editor.selections[0].head > suggest.start) {
        suggest_after_typing("", 0);
    } else {
        close_suggestions();
    }
}

static int by_place(const void *a, const void *b) {
    const TextEdit *x = a;
    const TextEdit *y = b;

    return (x->start < y->start) - (x->start > y->start);
}

static const Suggestion *selected_suggestion(void) {
    size_t count;
    bool incomplete;
    const Suggestion *suggestions = server_suggestions(app.server, &count, &incomplete);

    return &suggestions[suggest.list.shown[suggest.list.selected]];
}

// Then Enter should start a new line, as if the list weren't there.
static bool already_typed(const Suggestion *suggestion) {
    size_t length = strlen(suggestion->edits[0].text);
    TextEdit edit = server_edit_now(app.server, suggestion, 0);

    if (suggestion->edit_count > 1 || edit.end - edit.start != length) {
        return false;
    }

    char *typed = allocate(length);
    buffer_read(app.left.editor.buffer, edit.start, length, typed);
    bool same = memcmp(typed, edit.text, length) == 0;
    free(typed);

    return same;
}

static size_t matched_offset(const Editor *editor, const char *text, size_t offset) {
    size_t matched;
    free(match_newlines(editor, text, offset, &matched));

    return matched;
}

static void accept_suggestion(void) {
    Editor *editor = &app.left.editor;
    const Suggestion *suggestion = selected_suggestion();
    size_t head = editor->selections[0].head;
    TextEdit *edits = allocate(suggestion->edit_count * sizeof *edits);

    for (size_t i = 0; i < suggestion->edit_count; i++) {
        edits[i] = server_edit_now(app.server, suggestion, i);
    }

    const char *text = edits[0].text;
    size_t length = strlen(text);
    char closing;

    // It can end with the quote that Swan already added.
    if (length > 0 && edits[0].end == head && editor_at_pair_end(editor) &&
        buffer_read(editor->buffer, head, 1, &closing) == 1 && closing == text[length - 1]) {
        edits[0].end++;
    }

    qsort(edits, suggestion->edit_count, sizeof *edits, by_place);
    editor_checkpoint(editor, EDIT_OTHER, head);

    // From the end of the text to its start, so that no edit moves another.
    for (size_t i = 0; i < suggestion->edit_count; i++) {
        size_t size;
        char *matched = match_newlines(editor, edits[i].text, strlen(edits[i].text), &size);
        editor_change(editor, edits[i].start, edits[i].end, matched, size);

        if (edits[i].text == text) {
            size_t start = matched_offset(editor, text, suggestion->select_start);
            size_t end = matched_offset(editor, text, suggestion->select_end);
            editor_select(editor, edits[i].start + start, edits[i].start + end);

            // Typing the quote after class="" goes past the one that is there.
            if (start == end && start > 0 && start < size && pairs_closing(matched[start - 1]) == matched[start]) {
                editor_add_pair(editor);
            }
        }

        free(matched);
    }

    free(edits);
    editor_moved(editor);
    close_suggestions();
    scroll_to_cursor(&app.left.view, editor, REVEAL_NEAREST);
}

bool suggestions_visible(void) {
    return suggest.open && suggest.list.count > 0 && focused() == &app.left.editor;
}

static Box suggestions_box(void) {
    size_t count;
    bool incomplete;

    return suggestion_box(&app.left.view, view_character(&app.left.view, &app.left.editor, suggest.start),
                          server_suggestions(app.server, &count, &incomplete), &suggest.list);
}

bool over_suggestions(float x, float y) {
    return suggestions_visible() && inside(suggestions_box(), x - app.left.x, y - app.left.y);
}

bool run_in_suggestions(Command command) {
    switch (command) {
    case COMMAND_UP:
        suggestions_move(&suggest.list, -1);
        return true;
    case COMMAND_DOWN:
        suggestions_move(&suggest.list, 1);
        return true;
    case COMMAND_PAGE_UP:
        suggestions_move(&suggest.list, -(long)suggest.list.rows);
        return true;
    case COMMAND_PAGE_DOWN:
        suggestions_move(&suggest.list, (long)suggest.list.rows);
        return true;
    case COMMAND_CANCEL:
        close_suggestions();
        return true;
    case COMMAND_NEWLINE:
    case COMMAND_TAB:
        if (already_typed(selected_suggestion())) {
            return false;
        }

        accept_suggestion();
        return true;
    default:
        return false;
    }
}

void click_suggestion(float y) {
    suggest.list.selected = suggestion_at(&app.left.view, suggestions_box(), &suggest.list, y - app.left.y);
    accept_suggestion();
}

void scroll_suggestions(long rows) {
    suggestions_scroll(&suggest.list, rows);
    platform_redraw();
}

void draw_visible_suggestions(Frame *frame, const Theme *theme) {
    if (suggestions_visible()) {
        size_t count;
        bool incomplete;
        const Suggestion *suggestions = server_suggestions(app.server, &count, &incomplete);
        size_t first = frame->count;
        draw_suggestions(frame, &app.left.view, theme, suggestions_box(), suggestions, &suggest.list);
        frame_move(frame, first, app.left.x, app.left.y);
    }
}
