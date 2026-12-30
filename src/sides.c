#include "sides.h"

#include "actions/commanding.h"
#include "app.h"
#include "documents/choosing.h"
#include "editor/text/allocate.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/suggesting.h"
#include "searching.h"
#include "sidebar/naming.h"
#include "sidebar/sidebar.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

App app;

const char *name_of(const char *path) {
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

char *folder_of(const char *path) {
    char *folder = duplicate(path);
    char *slash = strrchr(folder, '/');

    if (slash) {
        slash[slash == folder] = 0;
    }

    return folder;
}

char *path_in_folder(const char *folder, const char *name) {
    size_t length = strlen(folder);
    size_t size = length + strlen(name) + 2;
    char *path = allocate(size);
    snprintf(path, size, "%s%s%s", folder, length > 0 && folder[length - 1] == '/' ? "" : "/", name);

    return path;
}

const char *rest_of_path(const char *folder, const char *path) {
    size_t length = strlen(folder);
    length -= length == 1 && *folder == '/';

    return strncmp(folder, path, length) == 0 && (path[length] == '/' || !path[length]) ? path + length : NULL;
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

bool character_at(float x, float y, size_t *offset) {
    return y >= app.left.y &&
           view_character_at(&app.left.view, &app.left.editor, x - app.left.x, y - app.left.y, offset);
}

Editor *focused(void) {
    if (has_panel()) {
        return panel_field();
    }

    if (is_naming()) {
        return name_field();
    }

    return in_find_field() ? find_field() : &app.left.editor;
}

void place_sides(void) {
    app.left.x = sidebar_space();
    app.left.view.width = fmaxf(app.width - app.left.x, 1);
    app.left.y = tab_bar_space();
    app.left.view.height = fmaxf(app.height - app.left.y, 1);
    scroll_by(&app.left.view, &app.left.editor, 0, 0);
}

void set_font_size(float size) {
    size = fminf(fmaxf(size, FONT_SIZE_LEAST), FONT_SIZE_MOST);
    app.font_size = size;
    View *view = &app.left.view;
    double line = view->scroll_y / (double)view->font.line_height;
    view->font = platform_font(size, view->scale);
    view->scroll_y = line * (double)view->font.line_height;
    place_sides();
}

static Appearance appearance_for(ThemeSetting theme) {
    switch (theme) {
    case THEME_LIGHT:
        return APPEARANCE_LIGHT;
    case THEME_DARK:
        return APPEARANCE_DARK;
    case THEME_SYSTEM:
        break;
    }

    return APPEARANCE_SYSTEM;
}

void change_view(const ViewSettings *before, const ViewSettings *now) {
    if (now->font_size != before->font_size) {
        close_suggestions();
        close_popup();
        leave_link();
        set_font_size(now->font_size);
        platform_redraw();
    }

    if (now->theme != before->theme) {
        platform_appearance(appearance_for(now->theme));
    }
}

bool app_close_panel(void) {
    bool open = has_panel();

    if (open) {
        close_panel();
    }

    return open;
}
