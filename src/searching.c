#include "searching.h"

#include "editor/commands.h"
#include "editor/find.h"
#include "sides.h"
#include "text/allocate.h"
#include "view/draw.h"
#include "view/scroll.h"

#include <string.h>

static struct {
    Editor field;
    bool open;
    bool focused;
    bool missing;
    size_t origin;
} search;

void start_searching(void) {
    editor_open(&search.field, NULL, 0);
    search.field.single_line = true;
}

Editor *find_field(void) {
    return &search.field;
}

bool in_find_field(void) {
    return search.open && search.focused;
}

void leave_find_field(void) {
    search.focused = false;
}

bool is_finding(void) {
    return search.open;
}

void find_starts_at(size_t offset) {
    search.missing = false;
    search.origin = offset;
}

void close_find(void) {
    search.open = false;
    search.focused = false;
    editor_compose(&search.field, "", 0, 0);
    platform_redraw();
}

static char *query_text(size_t *length) {
    *length = buffer_length(search.field.buffer);
    char *query = allocate(*length);
    buffer_read(search.field.buffer, 0, *length, query);

    return query;
}

char *visible_query(size_t *length) {
    *length = 0;

    return search.open ? query_text(length) : NULL;
}

static void go_to_match(Match match) {
    editor_select(&app.side->editor, match.start, match.end);
    scroll_to_cursor(&app.side->view, &app.side->editor, REVEAL_CENTER);
}

static void find_from(bool forward, size_t from) {
    size_t length;
    char *query = query_text(&length);
    const Buffer *buffer = app.side->editor.buffer;
    size_t end = buffer_length(buffer);
    Match match;
    bool found;

    if (forward) {
        found = find_first(buffer, query, length, from, end, &match) ||
                find_first(buffer, query, length, 0, from, &match);
    } else {
        found = find_last(buffer, query, length, 0, from, &match) ||
                find_last(buffer, query, length, from, end, &match);
    }

    search.missing = !found && length > 0;

    if (found) {
        go_to_match(match);
    }

    free(query);
}

void update_find(void) {
    if (buffer_length(search.field.buffer) == 0) {
        search.missing = false;
        editor_select(&app.side->editor, search.origin, search.origin);
        return;
    }

    find_from(true, search.origin);
}

void open_find(void) {
    const Selection *selection = &app.side->editor.selections[0];
    size_t start = selection_start(selection);
    size_t length = selection_end(selection) - start;
    const Buffer *buffer = app.side->editor.buffer;
    bool one_line = buffer_line_at(buffer, start) == buffer_line_at(buffer, start + length);
    search.open = true;
    search.focused = true;
    search.origin = start;
    search.missing = false;
    editor_run(&search.field, COMMAND_SELECT_ALL, false, 1);

    if (length > 0 && length < 1000 && one_line) {
        char *text = allocate(length);
        buffer_read(buffer, start, length, text);
        editor_insert(&search.field, text, length, EDIT_OTHER);
        editor_run(&search.field, COMMAND_SELECT_ALL, false, 1);
        free(text);
    }
}

void find_again(bool forward) {
    const Selection *selection = &app.side->editor.selections[0];

    if (buffer_length(search.field.buffer) == 0) {
        open_find();
        return;
    }

    find_from(forward, forward ? selection_end(selection) : selection_start(selection));
    search.origin = selection_start(&app.side->editor.selections[0]);
}

bool over_find_bar(float x, float y) {
    return search.open && inside(find_bar_box(&app.side->view), x - app.side->x, y - app.side->y);
}

static size_t field_offset(float x) {
    Box box = find_bar_box(&app.side->view);
    View inner = find_bar_view(&app.side->view, &search.field);
    float left = x - app.side->x - box.x - 12 + view_text_left(&inner, &search.field);

    return view_offset_at(&inner, &search.field, left, VIEW_TOP + 1);
}

void click_find_field(float x, int clicks, bool extend) {
    size_t offset = field_offset(x);
    search.focused = true;
    editor_select(&search.field, extend ? search.field.selections[0].anchor : offset, offset);

    if (clicks >= 2) {
        editor_run(&search.field, COMMAND_SELECT_ALL, false, 1);
    }
}

void drag_in_find_field(float x) {
    editor_select(&search.field, search.field.selections[0].anchor, field_offset(x));
}

Box find_cursor(void) {
    Box box = find_bar_box(&app.side->view);
    View inner = find_bar_view(&app.side->view, &search.field);
    Box cursor = view_cursor(&inner, &search.field);
    cursor.x += box.x + 12 - view_text_left(&inner, &search.field);
    cursor.y = box.y + 8;

    return cursor;
}

void draw_find(Frame *frame, const Theme *theme, bool cursor_visible) {
    if (search.open) {
        size_t first = frame->count;
        draw_find_bar(frame, &app.side->view, &search.field, theme,
                      (FindBarState){search.focused, cursor_visible, search.missing});
        frame_move(frame, first, app.side->x, app.side->y);
    }
}

void stop_searching(void) {
    editor_close(&search.field);
    memset(&search, 0, sizeof search);
}
