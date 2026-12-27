#include "commanding.h"

#include "action.h"
#include "app.h"
#include "blinking.h"
#include "editor/find.h"
#include "editor/text/allocate.h"
#include "language/information.h"
#include "language/suggesting.h"
#include "mouse.h"
#include "sides.h"
#include "view/draw.h"
#include "view/panel.h"

#include <stdlib.h>
#include <string.h>

static struct {
    Editor field;
    bool open;
    // The actions that fit what is typed.
    const Action **found;
    size_t found_count;
    size_t selected;
    size_t top;
} panel;

static bool fits(const Action *action, const char *query, size_t length) {
    size_t name_length = strlen(action->name);
    Buffer *name = buffer_new(duplicate(action->name), name_length);
    Match match;
    bool found = length == 0 || find_first(name, query, length, 0, name_length, &match);
    buffer_free(name);

    return found;
}

static void find_actions(void) {
    size_t length = buffer_length(panel.field.buffer);
    char *query = allocate(length);
    buffer_read(panel.field.buffer, 0, length, query);
    size_t count = 0;

    for (const Action *action = first_action(); action; action = action->next) {
        count++;
    }

    panel.found = reallocate(panel.found, count * sizeof *panel.found);
    panel.found_count = 0;
    panel.selected = 0;
    panel.top = 0;

    for (const Action *action = first_action(); action; action = action->next) {
        if (fits(action, query, length)) {
            panel.found[panel.found_count++] = action;
        }
    }

    free(query);
}

static View whole_window(void) {
    View view = app.left.view;
    view.width = app.width;
    view.height = app.height;

    return view;
}

static size_t visible_rows(const View *view) {
    size_t rows = panel_row_limit(view);

    return panel.found_count < rows ? panel.found_count : rows;
}

// The rows scroll only as far as it takes to see the selected one.
static size_t first_row(const View *view) {
    size_t rows = visible_rows(view);

    // The window may have grown since.
    if (panel.top > panel.found_count - rows) {
        panel.top = panel.found_count - rows;
    }

    if (panel.selected < panel.top) {
        panel.top = panel.selected;
    } else if (rows > 0 && panel.selected >= panel.top + rows) {
        panel.top = panel.selected + 1 - rows;
    }

    return panel.top;
}

static void show_change(void) {
    restart_blink();
    platform_redraw();
}

void start_panel(void) {
    editor_open(&panel.field, NULL, 0);
    panel.field.single_line = true;
}

void close_panel(void) {
    if (panel.open) {
        panel.open = false;
        editor_compose(&panel.field, "", 0, 0);
        stop_dragging();
        show_change();
    }
}

void toggle_panel(void) {
    if (panel.open) {
        close_panel();
        return;
    }

    close_popup();
    close_suggestions();
    stop_dragging();
    editor_close(&panel.field);
    start_panel();
    panel.open = true;
    find_actions();
    show_change();
}

bool has_panel(void) {
    return panel.open;
}

Editor *panel_field(void) {
    return &panel.field;
}

bool run_in_panel(Command command, bool extend) {
    if (command == COMMAND_CANCEL) {
        close_panel();
        return true;
    }

    if (!command_edits(command)) {
        return false;
    }

    if (command == COMMAND_UP || command == COMMAND_DOWN) {
        size_t last = panel.found_count > 0 ? panel.found_count - 1 : 0;
        panel.selected -= command == COMMAND_UP && panel.selected > 0;
        panel.selected += command == COMMAND_DOWN && panel.selected < last;
        show_change();
        return true;
    }

    uint64_t before = panel.field.revision;
    editor_run(&panel.field, command, extend, 1);

    if (panel.field.revision != before) {
        find_actions();
    }

    show_change();

    return true;
}

void type_in_panel(const char *text, size_t length, size_t start, size_t end) {
    editor_compose(&panel.field, "", 0, 0);

    if (start != NO_REPLACEMENT) {
        editor_select(&panel.field, start, end);
    }

    editor_insert(&panel.field, text, length, start == NO_REPLACEMENT ? EDIT_TYPE : EDIT_OTHER);
    find_actions();
    show_change();
}

void compose_in_panel(const char *text, size_t length, size_t cursor) {
    editor_compose(&panel.field, text, length, cursor);
    show_change();
}

bool over_panel(float x, float y) {
    View view = whole_window();

    return panel.open && inside(panel_box(&view, visible_rows(&view)), x, y);
}

bool over_panel_field(float x, float y) {
    View view = whole_window();

    return panel.open && inside(panel_box(&view, 0), x, y);
}

static size_t offset_at(float x) {
    View view = whole_window();

    return field_offset(&view, &panel.field, panel_text_box(&view), x);
}

bool select_in_panel(float x, float y) {
    if (!over_panel(x, y) || over_panel_field(x, y)) {
        return false;
    }

    View view = whole_window();
    size_t row = panel_row_at(&view, y);
    size_t last = visible_rows(&view) - 1;
    panel.selected = first_row(&view) + (row < last ? row : last);
    platform_redraw();

    return true;
}

void run_selected(void) {
    if (panel.selected < panel.found_count) {
        void (*run)(void) = panel.found[panel.selected]->run;
        close_panel();
        run();
    }
}

void click_panel_field(float x, int clicks, bool extend) {
    size_t offset = offset_at(x);
    editor_select(&panel.field, extend ? panel.field.selections[0].anchor : offset, offset);

    if (clicks >= 2) {
        editor_run(&panel.field, COMMAND_SELECT_ALL, false, 1);
    }

    show_change();
}

void drag_in_panel_field(float x) {
    editor_select(&panel.field, panel.field.selections[0].anchor, offset_at(x));
    show_change();
}

Box panel_cursor(void) {
    View view = whole_window();

    return field_cursor(&view, &panel.field, panel_text_box(&view));
}

void draw_open_panel(Frame *frame, const Theme *theme, bool cursor_visible) {
    if (!panel.open) {
        return;
    }

    View view = whole_window();
    PanelRows rows = {.count = visible_rows(&view)};
    const char *names[PANEL_ROW_LIMIT];
    size_t top = first_row(&view);

    for (size_t i = 0; i < rows.count; i++) {
        names[i] = panel.found[top + i]->name;
    }

    rows.names = names;
    rows.selected = panel.selected - top;
    draw_panel(frame, &view, &panel.field, theme, rows, cursor_visible);
}

void stop_panel(void) {
    editor_close(&panel.field);
    free(panel.found);
    memset(&panel, 0, sizeof panel);
}
