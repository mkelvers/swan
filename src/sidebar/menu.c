#include "menu.h"

#include "acting.h"
#include "sidebar.h"
#include "sides.h"
#include "view/menu.h"

enum { ROW_LIMIT = 10 };

static struct {
    bool open;
    Menu menu;
    MenuRow rows[ROW_LIMIT];
    Act acts[ROW_LIMIT];
} shown;

static View whole_window(void) {
    View view = app.left.view;
    view.width = app.width;
    view.height = app.height;

    return view;
}

static void add(Act what, const char *name, bool divided) {
    shown.acts[shown.menu.count] = what;
    shown.rows[shown.menu.count++] = (MenuRow){name, can_act(what), divided};
}

void open_menu(float x, float y) {
    shown.menu = (Menu){.x = x, .y = y, .rows = shown.rows, .selected = SIZE_MAX};
    bool selected = selected_place() != SIZE_MAX;
    add(ACT_NEW_FILE, "New File", false);
    add(ACT_NEW_FOLDER, "New Folder", false);

    if (selected) {
        add(ACT_CUT, "Cut", true);
        add(ACT_COPY, "Copy", false);
    }

    add(ACT_PASTE, "Paste", !selected);

    if (selected) {
        add(ACT_DUPLICATE, "Duplicate", false);
        add(ACT_RENAME, "Rename", true);
        add(ACT_DELETE, "Delete", false);
    }

    add(ACT_UNDO, "Undo", true);
    add(ACT_REDO, "Redo", false);
    shown.open = true;
    platform_redraw();
}

void close_menu(void) {
    if (shown.open) {
        shown.open = false;
        platform_redraw();
    }
}

bool has_menu(void) {
    return shown.open;
}

static void step(bool down) {
    size_t count = shown.menu.count;
    size_t row = shown.menu.selected < count ? shown.menu.selected : down ? count - 1 : 0;

    // New File can always be done, so this ends.
    do {
        row = down ? (row + 1) % count : (row + count - 1) % count;
    } while (!shown.rows[row].enabled);

    shown.menu.selected = row;
    platform_redraw();
}

bool run_in_menu(Command command) {
    switch (command) {
    case COMMAND_UP:
    case COMMAND_DOWN:
        step(command == COMMAND_DOWN);
        return true;
    case COMMAND_CANCEL:
        close_menu();
        return true;
    default:
        return false;
    }
}

void select_in_menu(float x, float y) {
    View view = whole_window();
    size_t row;

    if (shown.open) {
        shown.menu.selected = menu_row_at(&view, &shown.menu, x, y, &row) && shown.rows[row].enabled ? row : SIZE_MAX;
        platform_redraw();
    }
}

void choose_in_menu(void) {
    size_t row = shown.menu.selected;

    if (row < shown.menu.count && shown.rows[row].enabled) {
        close_menu();
        act(shown.acts[row]);
    }
}

void click_menu(float x, float y) {
    View view = whole_window();

    if (inside(menu_box(&view, &shown.menu), x, y)) {
        select_in_menu(x, y);
        choose_in_menu();
    } else {
        close_menu();
    }
}

void draw_open_menu(Frame *frame, const Theme *theme) {
    if (shown.open) {
        View view = whole_window();
        draw_menu(frame, &view, theme, &shown.menu);
    }
}
