#include "sides.h"

#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/choosing.h"
#include "documents/document.h"
#include "documents/opening.h"
#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/previewing.h"
#include "language/suggesting.h"
#include "searching.h"
#include "sidebar/sidebar.h"
#include "view/draw.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

App app;

const char *name_of(const char *path) {
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

bool inside(Box box, float x, float y) {
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

bool same_stamp(FileStamp a, FileStamp b) {
    return a.file == b.file && a.size == b.size && a.modified == b.modified;
}

bool exists(FileStamp stamp) {
    return stamp.file != 0;
}

Side *side_at(float x) {
    return app.right.path && x >= app.right.x ? &app.right : &app.left;
}

bool character_at(const Side *side, float x, float y, size_t *offset) {
    return y >= side->y && view_character_at(&side->view, &side->editor, x - side->x, y - side->y, offset);
}

Editor *focused(void) {
    if (has_panel()) {
        return panel_field();
    }

    return in_find_field() ? find_field() : &app.side->editor;
}

void focus_side(Side *side) {
    if (app.side == side) {
        return;
    }

    close_popup();
    close_suggestions();
    close_find();
    app.side = side;
    app_mouse_up();
    restart_blink();
    platform_redraw();
}

void place_sides(void) {
    bool open = app.right.path;
    app.left.x = sidebar_space();
    float room = app.width - app.left.x;
    app.left.view.width = fmaxf(open ? floorf(room / 2) : room, 1);
    app.left.y = tab_bar_space();
    app.left.view.height = fmaxf(app.height - app.left.y, 1);
    app.right.x = app.left.x + app.left.view.width + 1;
    app.right.y = app.left.y + source_header_height(&app.right.view);
    app.right.view.width = fmaxf(app.width - app.right.x, 1);
    app.right.view.height = fmaxf(app.height - app.right.y, 1);
    scroll_by(&app.left.view, &app.left.editor, 0, 0);
    scroll_by(&app.right.view, &app.right.editor, 0, 0);
}

void set_font_size(float size) {
    size = size < 8 ? 8 : size > 40 ? 40 : size;
    app.font_size = size;
    Side *sides[] = {&app.left, &app.right};

    for (size_t i = 0; i < 2; i++) {
        View *view = &sides[i]->view;
        double line = view->scroll_y / (double)view->font.line_height;
        view->font = platform_font(size, view->scale);
        view->scroll_y = line * (double)view->font.line_height;
    }

    place_sides();
}

void unload_side(Side *side) {
    clear_marks();
    syntax_close(side->syntax);
    side->syntax = NULL;
    free(side->path);
    side->path = NULL;
    editor_close(&side->editor);
    editor_open(&side->editor, NULL, 0);
}

bool load_side(Side *side, const char *path, char error[ERROR_LIMIT]) {
    LoadedFile file;

    if (!document_load(path, &file, error)) {
        return false;
    }

    char *own = duplicate(path);
    unload_side(side);
    editor_close(&side->editor);
    editor_open(&side->editor, file.bytes, file.length);
    side->path = own;
    side->stamp = file.stamp;
    side->view.scroll_x = 0;
    side->view.scroll_y = 0;
    side->view.widest = 0;
    side->syntax = syntax_open(own, side->editor.buffer);
    platform_redraw();

    return true;
}

bool is_on_left(const char *path) {
    if (!app.left.path) {
        return false;
    }

    FileStamp left = platform_stamp(app.left.path);

    return strcmp(app.left.path, path) == 0 || (exists(left) && same_stamp(left, platform_stamp(path)));
}

bool on_screen(const char *path) {
    return is_on_left(path) || (app.right.path && strcmp(app.right.path, path) == 0);
}

bool load_right(const char *path, char error[ERROR_LIMIT]) {
    if (!load_side(&app.right, path, error)) {
        return false;
    }

    server_show(app.server, app.right.path, app.right.editor.buffer);
    close_unneeded_server();
    place_sides();
    platform_redraw();

    return true;
}

void close_right(void) {
    focus_side(&app.left);
    server_show(app.server, NULL, NULL);
    close_unneeded_server();
    unload_side(&app.right);
    forget_visits(false);
    place_sides();
    platform_redraw();
}

bool app_close_source(void) {
    if (has_panel()) {
        close_panel();
        return true;
    }

    if (has_preview()) {
        close_preview();
        return true;
    }

    if (!app.right.path || app.side != &app.right) {
        return false;
    }

    close_right();

    return true;
}

static void reload_right(void) {
    char error[ERROR_LIMIT];
    double scroll_y = app.right.view.scroll_y;
    Position position = position_at(app.right.editor.buffer, app.right.editor.selections[0].head);

    if (popup_is_on(&app.right)) {
        close_popup();
    }

    if (app.side == &app.right) {
        app_mouse_up();
    }

    if (!load_right(app.right.path, error)) {
        close_right();
        return;
    }

    size_t head = position_offset(app.right.editor.buffer, position);
    editor_select(&app.right.editor, head, head);
    scroll_by(&app.right.view, &app.right.editor, 0, scroll_y);
}

void reload_right_if_changed(void) {
    if (app.right.path) {
        FileStamp now = platform_stamp(app.right.path);

        if (exists(now) && !same_stamp(now, app.right.stamp)) {
            reload_right();
        }
    }
}
