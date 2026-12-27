#include "sidebar.h"

#include "actions/commanding.h"
#include "app.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "ignored.h"
#include "tree.h"
#include "view/file_list.h"
#include "workspace.h"

#include <math.h>
#include <string.h>

#define DEFAULT_COLUMNS 24.5f
#define NARROWEST 120.0f
#define ROOM_FOR_TEXT 240.0f
#define EDGE_REACH 4.0f
// A busy program can change files all the time.
#define REFRESH_SECONDS 1.0

static struct {
    Tree tree;
    float columns; // The width that was chosen, or 0. A narrow window shows less of it.
    double scroll; // In rows, so that it stays in place when the size of the text changes.
    bool has_mouse;
    float x;
    float y;
    // The row of the current file, as long as the current tab has this path.
    char *found_for;
    size_t found;
    PlatformWatch *watch;
    bool refresh_planned;
    double refreshed;
} sidebar;

// Only one question at a time. Its answer is of no use once the rows have changed.
static struct {
    Tree tree;
    char *folder;
    bool running;
    bool outdated;
} question;

static void find_in_background(void *context) {
    find_ignored(&question.tree, question.folder);
}

static void ask_what_is_ignored(void);

static void show_ignored(void *context) {
    question.running = false;

    for (size_t i = 0; !question.outdated && i < question.tree.count; i++) {
        sidebar.tree.rows[i].ignored = question.tree.rows[i].ignored;
    }

    tree_free(&question.tree);
    free(question.folder);

    if (question.outdated) {
        ask_what_is_ignored();
    } else {
        platform_redraw();
    }
}

static void ask_what_is_ignored(void) {
    question.outdated = question.running;

    if (!question.running && sidebar.tree.count > 0) {
        question.running = true;
        question.tree = tree_copy(&sidebar.tree);
        question.folder = duplicate(workspace_folder());
        platform_background(find_in_background, show_ignored, NULL);
    }
}

static float fit_width(float width) {
    return fminf(fmaxf(NARROWEST, fminf(width, app.width - ROOM_FOR_TEXT)), app.width);
}

float sidebar_space(void) {
    float columns = sidebar.columns > 0 ? sidebar.columns : DEFAULT_COLUMNS;

    return workspace_folder() ? fit_width(roundf(2 * FILE_LIST_SIDE + columns * app.left.view.font.cell_width)) : 0;
}

static Box list_box(void) {
    return (Box){0, 0, sidebar_space(), app.height};
}

static void scroll_to(double scroll) {
    double visible = (double)((list_box().height - 2 * FILE_LIST_PADDING) / file_row_height(&app.left.view));
    sidebar.scroll = fmax(0, fmin(scroll, (double)sidebar.tree.count - visible));
}

static void rows_changed(void) {
    free(sidebar.found_for);
    sidebar.found_for = NULL;
    ask_what_is_ignored();
    platform_redraw();
}

static bool shows_contents(const char *folder, size_t length) {
    const char *workspace = workspace_folder();

    if (strlen(workspace) == length && strncmp(workspace, folder, length) == 0) {
        return true;
    }

    for (size_t i = 0; i < sidebar.tree.count; i++) {
        const TreeRow *row = &sidebar.tree.rows[i];

        if (row->open && strlen(row->path) == length && strncmp(row->path, folder, length) == 0) {
            return true;
        }
    }

    return false;
}

static void refresh_as_planned(void *context) {
    sidebar.refresh_planned = false;
    sidebar.refreshed = platform_time();
    refresh_sidebar();
}

static void folder_changed(void *context, const char *path) {
    static const char rules[] = "/.git/info";
    size_t length = strlen(path);
    size_t rules_length = strlen(rules);

    // Git changes its own folder often, but only this part has rules about what to ignore.
    if (length > rules_length && strcmp(path + length - rules_length, rules) == 0) {
        length -= rules_length;
    }

    if (!sidebar.refresh_planned && shows_contents(path, length)) {
        double wait = sidebar.refreshed + REFRESH_SECONDS - platform_time();
        sidebar.refresh_planned = true;
        platform_after(fmax(0, fmin(wait, REFRESH_SECONDS)), refresh_as_planned, NULL);
    }
}

void restart_sidebar(void) {
    const char *folder = workspace_folder();
    char error[ERROR_LIMIT];
    sidebar.scroll = 0;
    bool readable = true;
    platform_unwatch(sidebar.watch);
    // It starts before the list is read, so that no change is missed.
    sidebar.watch = folder ? platform_watch(folder, folder_changed, NULL) : NULL;

    if (folder) {
        readable = tree_read(&sidebar.tree, folder, error);
    } else {
        tree_free(&sidebar.tree);
    }

    rows_changed();
    place_sides();

    if (!readable) {
        tell_unopened(folder, error);
    }
}

void refresh_sidebar(void) {
    if (workspace_folder()) {
        tree_refresh(&sidebar.tree, workspace_folder());
        rows_changed();
    }
}

bool over_sidebar(float x, float y) {
    return inside((Box){0, 0, sidebar_space(), app.height}, x, y);
}

static bool row_at(float x, float y, size_t *index) {
    Box list = list_box();

    if (!inside(list, x, y)) {
        return false;
    }

    double row = floor((double)((y - list.y - FILE_LIST_PADDING) / file_row_height(&app.left.view)) + sidebar.scroll);

    if (row < 0 || row >= (double)sidebar.tree.count) {
        return false;
    }

    *index = (size_t)row;

    return true;
}

static void toggle_folder(size_t index) {
    char error[ERROR_LIMIT];
    bool readable = true;

    if (sidebar.tree.rows[index].open) {
        tree_close(&sidebar.tree, index);
    } else {
        readable = tree_open(&sidebar.tree, index, error);
    }

    rows_changed();

    if (!readable) {
        char *path = duplicate(sidebar.tree.rows[index].path);
        refresh_sidebar();
        tell_unopened(path, error);
        free(path);
    }
}

static void open_listed(const char *path) {
    // It may have changed since it was listed. A missing path would open as a new file, and a folder as a workspace.
    bool missing = !exists(platform_stamp(path)) && !tab_of(path);

    if (missing || platform_is_folder(path)) {
        refresh_sidebar();
    }

    if (missing) {
        tell_unopened(path, "The file no longer exists.");
    } else if (!platform_is_folder(path)) {
        app_open(path);
    }
}

void click_sidebar(float x, float y) {
    size_t index;

    if (!row_at(x, y, &index)) {
        return;
    }

    if (sidebar.tree.rows[index].folder) {
        toggle_folder(index);
        return;
    }

    char *path = duplicate(sidebar.tree.rows[index].path);
    open_listed(path);
    free(path);
}

void scroll_sidebar(float y) {
    scroll_to(sidebar.scroll + (double)(y / file_row_height(&app.left.view)));
    platform_redraw();
}

void move_over_sidebar(float x, float y) {
    bool was = sidebar.has_mouse;
    sidebar.has_mouse = over_sidebar(x, y);
    sidebar.x = x;
    sidebar.y = y;

    if (was || sidebar.has_mouse) {
        platform_redraw();
    }
}

void leave_sidebar(void) {
    move_over_sidebar(-1, -1);
}

bool over_sidebar_edge(float x, float y) {
    float edge = sidebar_space();

    return edge > 0 && fabsf(x - edge) < EDGE_REACH && y >= 0 && y < app.height;
}

void drag_sidebar_edge(float x) {
    sidebar.columns = (roundf(fit_width(x)) - 2 * FILE_LIST_SIDE) / app.left.view.font.cell_width;
    place_sides();
    platform_redraw();
}

// The same file can have several paths, such as one through a link or with an accent written in another way.
static size_t find_row(const char *path) {
    const Tree *tree = &sidebar.tree;

    for (size_t i = 0; i < tree->count; i++) {
        if (!tree->rows[i].folder && strcmp(tree->rows[i].path, path) == 0) {
            return i;
        }
    }

    FileStamp stamp = platform_stamp(path);

    for (size_t i = 0; exists(stamp) && i < tree->count; i++) {
        const TreeRow *row = &tree->rows[i];

        if (!row->folder && row->file == stamp.file && same_stamp(stamp, platform_stamp(row->path))) {
            return i;
        }
    }

    return SIZE_MAX;
}

static size_t current_row(void) {
    const char *path = current_tab() ? app.left.path : NULL;

    if (!path) {
        return SIZE_MAX;
    }

    if (!sidebar.found_for || strcmp(sidebar.found_for, path) != 0) {
        free(sidebar.found_for);
        sidebar.found_for = duplicate(path);
        sidebar.found = find_row(path);
    }

    return sidebar.found;
}

static void draw_rows(Frame *frame, const Theme *theme, Box list) {
    const View *view = &app.left.view;
    float height = file_row_height(view);
    size_t current = current_row();
    size_t under = SIZE_MAX;

    // Rows may have moved under a mouse that didn't.
    if (sidebar.has_mouse && !has_panel() && !over_sidebar_edge(sidebar.x, sidebar.y)) {
        row_at(sidebar.x, sidebar.y, &under);
    }

    // One more, for the space above the first row.
    for (size_t i = sidebar.scroll < 1 ? 0 : (size_t)sidebar.scroll - 1; i < sidebar.tree.count; i++) {
        double top = (double)(list.y + FILE_LIST_PADDING) + ((double)i - sidebar.scroll) * (double)height;

        if (top >= (double)(list.y + list.height)) {
            break;
        }

        const TreeRow *row = &sidebar.tree.rows[i];
        FileRow shown = {.name = name_of(row->path),
                         .depth = row->depth,
                         .folder = row->folder,
                         .open = row->open,
                         .current = i == current,
                         .under_mouse = i == under,
                         .ignored = row->ignored};
        draw_file_row(frame, view, theme, view_snap(view, top), list.width, shown);
    }
}

void draw_sidebar(Frame *frame, const Theme *theme) {
    if (!workspace_folder()) {
        return;
    }

    Box list = list_box();
    // The window may have grown, or the list become shorter.
    scroll_to(sidebar.scroll);
    draw_file_list(frame, theme, list.width, app.height);
    draw_rows(frame, theme, list);
    float content = (float)sidebar.tree.count * file_row_height(&app.left.view) + 2 * FILE_LIST_PADDING;

    if (content > list.height) {
        float above = (float)sidebar.scroll * file_row_height(&app.left.view);
        draw_file_scroll(frame, &app.left.view, theme, list, above / content, list.height / content);
    }
}

void stop_sidebar(void) {
    platform_unwatch(sidebar.watch);
    tree_free(&sidebar.tree);
    free(sidebar.found_for);
    memset(&sidebar, 0, sizeof sidebar);
    question.outdated = question.running;
}
