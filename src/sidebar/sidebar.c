#include "sidebar.h"

#include "acting.h"
#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "changing.h"
#include "documents/changes.h"
#include "documents/marking.h"
#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "dragging.h"
#include "git/folder.h"
#include "git/git.h"
#include "language/information.h"
#include "language/suggesting.h"
#include "menu.h"
#include "naming.h"
#include "tracking.h"
#include "tree.h"
#include "view/draw.h"
#include "view/file_list.h"
#include "workspace.h"

#include <math.h>
#include <string.h>

#define DEFAULT_COLUMNS 24.5f
#define NARROWEST 120.0f
#define ROOM_FOR_TEXT 240.0f
#define EDGE_REACH 4.0f
#define REFRESH_SECONDS 1.0

static struct {
    Tree tree;
    float columns;
    double scroll; // In rows, so that it stays in place when the size of the text changes.
    bool has_mouse;
    float x;
    float y;
    char *found_for;
    size_t found;
    bool focused;
    char *cursor;
    char *anchor;
    PlatformWatch *watch;
    PlatformWatch *git_watch;
    char *git_folder;
    bool refresh_planned;
    double refreshed;
    bool question_planned;
} sidebar;

static struct {
    Tree tree;
    char *folder;
    char *git_folder;
    bool running;
    bool outdated;
    double took;
    double answered;
} question;

static struct {
    Tree tree;
    char *folder;
    uint64_t begun_from;
    bool running;
    bool outdated;
} refreshing;

static struct {
    char **paths;
    size_t count;
} copies;

static void forget_copies(void) {
    free_paths(copies.paths, copies.count);
    copies.paths = NULL;
    copies.count = 0;
}

static void find_in_background(void *context) {
    // Only what Git takes, because the main thread can be too busy to show the answer for much longer.
    double start = platform_time();
    const char *const arguments[] = {"rev-parse", "--absolute-git-dir", NULL};
    question.git_folder = platform_has_program("git") ? git_line(question.folder, arguments) : NULL;
    track_rows(&question.tree, question.folder);
    question.took = platform_time() - start;
}

static void plan_question(double pause);

static void git_folder_changed(void *context, const char *path) {
    if (strcmp(path, sidebar.git_folder) == 0 && git_folder_differs(path)) {
        plan_question(REFRESH_SECONDS);
    }
}

static void stop_git_watch(void) {
    platform_unwatch(sidebar.git_watch);
    free(sidebar.git_folder);
    sidebar.git_watch = NULL;
    sidebar.git_folder = NULL;
}

static void watch_git_folder(const char *folder) {
    if (folder && sidebar.git_folder && strcmp(folder, sidebar.git_folder) == 0) {
        return;
    }

    stop_git_watch();

    if (folder && !rest_of_path(workspace_folder(), folder)) {
        sidebar.git_folder = duplicate(folder);
        sidebar.git_watch = platform_watch(folder, git_folder_changed, NULL);
    }
}

static void show_answer(void *context) {
    question.running = false;
    question.answered = platform_time();
    tree_learn(&sidebar.tree, &question.tree);

    if (workspace_folder() && strcmp(workspace_folder(), question.folder) == 0) {
        watch_git_folder(question.git_folder);
    }

    tree_free(&question.tree);
    free(question.folder);
    free(question.git_folder);

    if (question.outdated) {
        plan_question(0);
    }

    platform_redraw();
}

static void ask_git(void) {
    refresh_marks();
    refresh_changes();
    question.outdated = question.running;

    if (!question.running && sidebar.tree.count > 0) {
        question.running = true;
        question.tree = tree_copy(&sidebar.tree);
        question.folder = duplicate(workspace_folder());
        platform_background(find_in_background, show_answer, NULL);
    }
}

static void ask_as_planned(void *context) {
    sidebar.question_planned = false;
    ask_git();
}

// At least so long after the last answer. Git can take long in a large project, and shouldn't be busy all the time.
static void plan_question(double pause) {
    double wait = question.running ? 0 : question.answered - platform_time();
    wait += question.running ? 0 : fmax(pause, 2 * question.took);

    if (wait <= 0) {
        ask_git();
    } else if (!sidebar.question_planned) {
        sidebar.question_planned = true;
        platform_after(wait, ask_as_planned, NULL);
    }
}

static float fit_width(float width) {
    return fminf(fmaxf(NARROWEST, fminf(width, app.width - ROOM_FOR_TEXT)), app.width);
}

float sidebar_space(void) {
    float columns = sidebar.columns > 0 ? sidebar.columns : DEFAULT_COLUMNS;

    return workspace_folder() ? fit_width(roundf(2 * FILE_LIST_SIDE_PADDING + columns * app.left.view.font.cell_width))
                              : 0;
}

static Box list_box(void) {
    return (Box){0, 0, sidebar_space(), app.height};
}

static size_t index_of(const char *path) {
    for (size_t i = 0; path && i < sidebar.tree.count; i++) {
        if (strcmp(sidebar.tree.rows[i].path, path) == 0) {
            return i;
        }
    }

    return SIZE_MAX;
}

// SIZE_MAX without a field, if its row or folder is gone, or if that folder is closed. The one for a new name moves the
// rows from there on down.
static size_t name_row(void) {
    if (!is_naming() || old_name_path()) {
        return is_naming() ? index_of(old_name_path()) : SIZE_MAX;
    }

    size_t folder = index_of(new_name_folder());

    if (folder != SIZE_MAX) {
        return sidebar.tree.rows[folder].open ? folder + 1 : SIZE_MAX;
    }

    return strcmp(new_name_folder(), workspace_folder()) == 0 ? 0 : SIZE_MAX;
}

static size_t name_depth(void) {
    size_t index = index_of(old_name_path() ? old_name_path() : new_name_folder());

    return index == SIZE_MAX ? 0 : sidebar.tree.rows[index].depth + (new_name_folder() != NULL);
}

static bool has_new_name(void) {
    return new_name_folder() && name_row() != SIZE_MAX;
}

static void scroll_to(double scroll) {
    double visible = (double)((list_box().height - 2 * FILE_LIST_PADDING) / file_row_height(&app.left.view));
    sidebar.scroll = fmax(0, fmin(scroll, (double)(sidebar.tree.count + has_new_name()) - visible));
}

static size_t current_row(void);

static void show_rows(void) {
    free(sidebar.found_for);
    sidebar.found_for = NULL;

    if (is_naming() && name_row() == SIZE_MAX) {
        cancel_name();
    }

    check_name();
    platform_redraw();
}

static void rows_changed(void) {
    show_rows();
    plan_question(0);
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

static bool may_change_colors(const char *path) {
    // Of what Git does for itself, only what is directly in its folder counts.
    if (strstr(path, "/.git/")) {
        return false;
    }

    for (size_t i = 0; i < sidebar.tree.count; i++) {
        if (sidebar.tree.rows[i].ignored && rest_of_path(sidebar.tree.rows[i].path, path)) {
            return false;
        }
    }

    return strcmp(name_of(path), ".git") != 0 || git_folder_differs(path);
}

static void refresh_as_planned(void *context) {
    sidebar.refresh_planned = false;
    refresh_sidebar();
}

static void plan_refresh(void) {
    if (!sidebar.refresh_planned) {
        double wait = sidebar.refreshed + REFRESH_SECONDS - platform_time();
        sidebar.refresh_planned = true;
        platform_after(fmax(0, fmin(wait, REFRESH_SECONDS)), refresh_as_planned, NULL);
    }
}

static void folder_changed(void *context, const char *path) {
    // It may be in a folder that doesn't show. Its stamp tells whether it is the one that changed.
    if (current_tab() && app.left.path && rest_of_path(path, app.left.path)) {
        reload_if_changed();
    }

    static const char rules[] = "/.git/info";
    size_t length = strlen(path);
    size_t rules_length = strlen(rules);

    if (length > rules_length && strcmp(path + length - rules_length, rules) == 0) {
        length -= rules_length;
    }

    if (!shows_contents(path, length)) {
        if (may_change_colors(path)) {
            plan_question(REFRESH_SECONDS);
        }
    } else {
        plan_refresh();
    }
}

void restart_sidebar(void) {
    leave_rows();
    cancel_name();
    close_menu();
    forget_changes();
    forget_copies();
    const char *folder = workspace_folder();
    char error[ERROR_LIMIT];
    sidebar.scroll = 0;
    bool readable = true;
    platform_unwatch(sidebar.watch);
    stop_git_watch();
    git_folders_forget();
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

static void refresh_in_background(void *context) {
    tree_refresh(&refreshing.tree, refreshing.folder);
}

static void show_refreshed(void *context) {
    refreshing.running = false;
    sidebar.refreshed = platform_time();
    bool fits = refreshing.begun_from == sidebar.tree.version;

    if (fits) {
        tree_take(&sidebar.tree, &refreshing.tree);
        rows_changed();
    }

    // This refresh can have read the folder before the copies were there.
    bool read_copies = fits && !refreshing.outdated;

    if (read_copies && copies.count > 0 && sidebar.focused && !is_naming()) {
        show_in_sidebar((const char *const *)copies.paths, copies.count);
    }

    tree_free(&refreshing.tree);
    free(refreshing.folder);

    if (!fits || (!read_copies && copies.count > 0)) {
        refresh_sidebar();
    } else if (refreshing.outdated) {
        plan_refresh();
    } else {
        forget_copies();
    }
}

void refresh_sidebar(void) {
    refreshing.outdated = refreshing.running;

    if (!refreshing.running && workspace_folder()) {
        refreshing.running = true;
        refreshing.tree = tree_copy(&sidebar.tree);
        refreshing.begun_from = sidebar.tree.version;
        refreshing.folder = duplicate(workspace_folder());
        platform_background(refresh_in_background, show_refreshed, NULL);
    }
}

void show_copies(char *const *paths, size_t count) {
    forget_copies();
    copies.paths = allocate(count * sizeof *copies.paths);

    for (size_t i = 0; i < count; i++) {
        if (paths[i]) {
            copies.paths[copies.count++] = duplicate(paths[i]);
        }
    }

    refresh_sidebar();
}

void sidebar_changed(void) {
    show_rows();
    refresh_sidebar();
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

    if (row < 0 || row == (double)name_row()) {
        return false;
    }

    *index = (size_t)row - (has_new_name() && row > (double)name_row());

    if (*index >= sidebar.tree.count) {
        return false;
    }

    return true;
}

static void set_path(char **place, const char *path) {
    char *own = path ? duplicate(path) : NULL;
    free(*place);
    *place = own;
}

static void select_nothing(void) {
    for (size_t i = 0; i < sidebar.tree.count; i++) {
        sidebar.tree.rows[i].selected = false;
    }
}

bool in_sidebar(void) {
    return sidebar.focused;
}

void stay_in_sidebar(void) {
    close_popup();
    close_suggestions();
    sidebar.focused = true;
    platform_redraw();
}

void leave_rows(void) {
    if (sidebar.focused) {
        sidebar.focused = false;
        select_nothing();
        restart_blink();
        platform_redraw();
    }
}

static void reveal_row(size_t index) {
    double visible = (double)((list_box().height - 2 * FILE_LIST_PADDING) / file_row_height(&app.left.view));
    double row = (double)index;

    if (row < sidebar.scroll) {
        scroll_to(row);
    } else if (row + 1 > sidebar.scroll + visible) {
        scroll_to(row + 1 - visible);
    }
}

static void select_row(size_t index) {
    select_nothing();
    sidebar.tree.rows[index].selected = true;
    set_path(&sidebar.cursor, sidebar.tree.rows[index].path);
    set_path(&sidebar.anchor, sidebar.tree.rows[index].path);
    stay_in_sidebar();
}

static void select_up_to(size_t index) {
    size_t from = index_of(sidebar.anchor);

    if (!sidebar.focused || from == SIZE_MAX) {
        size_t current = current_row();
        from = current == SIZE_MAX ? index : current;
        set_path(&sidebar.anchor, sidebar.tree.rows[from].path);
    }

    select_nothing();

    for (size_t i = from < index ? from : index; i <= (from < index ? index : from); i++) {
        sidebar.tree.rows[i].selected = true;
    }

    set_path(&sidebar.cursor, sidebar.tree.rows[index].path);
    stay_in_sidebar();
}

void toggle_in_sidebar(float x, float y) {
    size_t index;

    if (row_at(x, y, &index)) {
        TreeRow *row = &sidebar.tree.rows[index];
        row->selected = !row->selected;
        set_path(&sidebar.cursor, row->path);
        set_path(&sidebar.anchor, row->path);
        stay_in_sidebar();
    }
}

void extend_in_sidebar(float x, float y) {
    size_t index;

    if (row_at(x, y, &index)) {
        select_up_to(index);
    }
}

void enter_sidebar(void) {
    size_t cursor = index_of(sidebar.cursor);
    size_t current = current_row();
    size_t index = current != SIZE_MAX ? current : cursor != SIZE_MAX ? cursor : 0;

    if (index < sidebar.tree.count) {
        select_row(index);
        reveal_row(index);
    } else if (workspace_folder()) {
        stay_in_sidebar();
    }
}

size_t selected_place(void) {
    for (size_t i = 0; i < sidebar.tree.count; i++) {
        if (sidebar.tree.rows[i].selected) {
            return i;
        }
    }

    return SIZE_MAX;
}

void select_place(size_t place) {
    if (place != SIZE_MAX && sidebar.tree.count > 0) {
        select_row(place < sidebar.tree.count ? place : sidebar.tree.count - 1);
    }
}

static double row_top(size_t row) {
    return (double)(list_box().y + FILE_LIST_PADDING) +
           ((double)row - sidebar.scroll) * (double)file_row_height(&app.left.view);
}

static Box name_text(void) {
    return name_text_box(&app.left.view, view_snap(&app.left.view, row_top(name_row())), list_box().width, name_depth());
}

void name_new_in_sidebar(const char *in, bool folder) {
    size_t index = index_of(in);
    char error[ERROR_LIMIT];

    if (index != SIZE_MAX && !sidebar.tree.rows[index].open && !tree_open(&sidebar.tree, index, error)) {
        tell_unopened(in, error);
        return;
    }

    name_new(in, folder);
    rows_changed();

    if (is_naming()) {
        reveal_row(name_row());
    }
}

void rename_in_sidebar(const char *path) {
    size_t index = index_of(path);

    if (index != SIZE_MAX) {
        name_again(path);
        reveal_row(index);
    }
}

bool over_name(float x, float y) {
    if (!is_naming() || !inside(list_box(), x, y)) {
        return false;
    }

    double top = row_top(name_row());

    return (double)y >= top && (double)y < top + (double)file_row_height(&app.left.view);
}

void click_name(float x, int clicks, bool extend) {
    click_name_field(name_text(), x, clicks, extend);
}

void drag_in_name(float x) {
    drag_in_name_field(name_text(), x);
}

Box name_cursor(void) {
    return field_cursor(&app.left.view, name_field(), name_text());
}

void open_sidebar_menu(float x, float y) {
    size_t index;

    if (!row_at(x, y, &index)) {
        leave_rows();
    } else if (!sidebar.tree.rows[index].selected) {
        select_row(index);
    } else {
        set_path(&sidebar.cursor, sidebar.tree.rows[index].path);
    }

    open_menu(x, y);
}

char **selected_paths(size_t *count) {
    char **paths = allocate(sidebar.tree.count * sizeof *paths);
    const TreeRow *inside_of = NULL;
    *count = 0;

    for (size_t i = 0; i < sidebar.tree.count; i++) {
        const TreeRow *row = &sidebar.tree.rows[i];
        inside_of = inside_of && row->depth > inside_of->depth ? inside_of : NULL;

        if (row->selected && !inside_of) {
            paths[(*count)++] = duplicate(row->path);
            inside_of = row;
        }
    }

    return paths;
}

void free_paths(char **paths, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(paths[i]);
    }

    free(paths);
}

char *selected_folder(void) {
    size_t index = index_of(sidebar.cursor);

    if (index == SIZE_MAX || !sidebar.tree.rows[index].selected) {
        index = selected_place();
    }

    if (index == SIZE_MAX) {
        return duplicate(workspace_folder());
    }

    const TreeRow *row = &sidebar.tree.rows[index];

    return row->folder ? duplicate(row->path) : folder_of(row->path);
}

void add_to_sidebar(const char *path) {
    tree_add(&sidebar.tree, workspace_folder(), path);
}

void remove_from_sidebar(const char *const *paths, size_t count) {
    tree_remove(&sidebar.tree, paths, count);
}

void move_in_sidebar(const char *from, const char *to) {
    tree_move(&sidebar.tree, workspace_folder(), from, to);
}

void show_in_sidebar(const char *const *paths, size_t count) {
    char ignored[ERROR_LIMIT];
    select_nothing();

    for (size_t i = 0; i < count; i++) {
        size_t folder_length = (size_t)(name_of(paths[i]) - paths[i]);

        if (i > 0 && strncmp(paths[i - 1], paths[i], folder_length) == 0 && !strchr(paths[i - 1] + folder_length, '/')) {
            continue;
        }

        for (size_t row = 0; row < sidebar.tree.count; row++) {
            const TreeRow *found = &sidebar.tree.rows[row];
            const char *rest = rest_of_path(found->path, paths[i]);

            if (rest && *rest && found->folder && !found->open) {
                tree_open(&sidebar.tree, row, ignored);
            }
        }
    }

    show_rows();

    size_t *rows = tree_find(&sidebar.tree, paths, count);

    for (size_t i = count; i-- > 0;) {
        size_t row = rows[i];

        if (row != SIZE_MAX) {
            sidebar.tree.rows[row].selected = true;
            set_path(&sidebar.cursor, paths[i]);
            set_path(&sidebar.anchor, paths[i]);
            reveal_row(row);
        }
    }

    free(rows);
    stay_in_sidebar();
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

bool press_sidebar(float x, float y) {
    size_t index;

    if (!row_at(x, y, &index)) {
        leave_rows();
        return false;
    }

    press_file(sidebar.tree.rows[index].path, x, y);

    return true;
}

void select_for_drag(const char *path) {
    size_t index = index_of(path);

    if (index != SIZE_MAX && !sidebar.tree.rows[index].selected) {
        select_row(index);
    }
}

char *folder_at(float x, float y) {
    size_t index;

    if (!inside(list_box(), x, y)) {
        return NULL;
    }

    if (!row_at(x, y, &index)) {
        return duplicate(workspace_folder());
    }

    const TreeRow *row = &sidebar.tree.rows[index];

    return row->folder ? duplicate(row->path) : folder_of(row->path);
}

void open_folder(const char *path) {
    size_t index = index_of(path);
    char ignored[ERROR_LIMIT];

    if (index != SIZE_MAX && !sidebar.tree.rows[index].open && tree_open(&sidebar.tree, index, ignored)) {
        rows_changed();
    }
}

void click_file(const char *pressed) {
    size_t index = index_of(pressed);

    if (index == SIZE_MAX) {
        return;
    }

    if (sidebar.tree.rows[index].folder) {
        select_row(index);
        toggle_folder(index);
        return;
    }

    leave_rows();
    char *path = duplicate(sidebar.tree.rows[index].path);
    open_listed(path);
    free(path);
}

static void go_to_row(size_t index, bool extend) {
    if (index >= sidebar.tree.count) {
        return;
    }

    if (extend) {
        select_up_to(index);
    } else {
        select_row(index);
    }

    reveal_row(index);
}

static void go_out(size_t index) {
    const TreeRow *row = &sidebar.tree.rows[index];

    if (row->folder && row->open) {
        toggle_folder(index);
        return;
    }

    for (size_t i = index; i-- > 0;) {
        if (sidebar.tree.rows[i].depth < row->depth) {
            go_to_row(i, false);
            return;
        }
    }
}

static void go_in(size_t index) {
    const TreeRow *row = &sidebar.tree.rows[index];

    if (row->folder && !row->open) {
        toggle_folder(index);
    } else if (row->folder && index + 1 < sidebar.tree.count && sidebar.tree.rows[index + 1].depth > row->depth) {
        go_to_row(index + 1, false);
    }
}

static void open_row(size_t index) {
    if (sidebar.tree.rows[index].folder) {
        toggle_folder(index);
        return;
    }

    char *path = duplicate(sidebar.tree.rows[index].path);
    leave_rows();
    open_listed(path);
    free(path);
}

static bool move_in_rows(Command command, bool extend) {
    size_t last = sidebar.tree.count - 1;
    size_t cursor = index_of(sidebar.cursor);
    bool lost = cursor == SIZE_MAX;
    cursor = lost ? 0 : cursor;

    switch (command) {
    case COMMAND_UP:
        go_to_row(cursor > 0 ? cursor - 1 : 0, extend);
        return true;
    case COMMAND_DOWN:
        go_to_row(lost ? 0 : cursor < last ? cursor + 1 : last, extend);
        return true;
    case COMMAND_LEFT:
        go_out(cursor);
        return true;
    case COMMAND_RIGHT:
        go_in(cursor);
        return true;
    case COMMAND_LINE_START:
    case COMMAND_DOCUMENT_START:
        go_to_row(0, extend);
        return true;
    case COMMAND_LINE_END:
        go_to_row(last, extend);
        return true;
    case COMMAND_DOCUMENT_END:
        open_row(cursor);
        return true;
    default:
        return false;
    }
}

bool run_in_sidebar(Command command, bool extend) {
    if (sidebar.tree.count > 0 && move_in_rows(command, extend)) {
        return true;
    }

    switch (command) {
    case COMMAND_CANCEL:
    case COMMAND_SIDEBAR:
        leave_rows();
        return true;
    case COMMAND_SELECT_ALL:
        for (size_t i = 0; i < sidebar.tree.count; i++) {
            sidebar.tree.rows[i].selected = true;
        }

        platform_redraw();
        return true;
    case COMMAND_CUT:
        act(ACT_CUT);
        return true;
    case COMMAND_COPY:
        act(ACT_COPY);
        return true;
    case COMMAND_PASTE:
        act(ACT_PASTE);
        return true;
    case COMMAND_DELETE_LINE_LEFT:
    case COMMAND_DELETE_LINE_RIGHT:
        act(ACT_DELETE);
        return true;
    case COMMAND_UNDO:
        act(ACT_UNDO);
        return true;
    case COMMAND_REDO:
        act(ACT_REDO);
        return true;
    default:
        // What moves in the text or edits it does nothing while the keys go to the files. Anything else leaves them and
        // runs.
        return command_edits(command);
    }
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
    sidebar.columns = (roundf(fit_width(x)) - 2 * FILE_LIST_SIDE_PADDING) / app.left.view.font.cell_width;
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

static void draw_drop_folder(Frame *frame, const Theme *theme, Box list) {
    if (!drop_folder()) {
        return;
    }

    size_t first = index_of(drop_folder());
    float top = list.y;
    float bottom = list.y + list.height;

    if (first != SIZE_MAX) {
        size_t end = first + 1;

        while (end < sidebar.tree.count && sidebar.tree.rows[end].depth > sidebar.tree.rows[first].depth) {
            end++;
        }

        top = view_snap(&app.left.view, row_top(first));
        bottom = view_snap(&app.left.view, row_top(end));
    }

    frame_rectangle(frame, 0, top, list.width - 1, bottom - top, (theme->accent & 0xFFFFFF00) | 0x30);
}

static void draw_rows(Frame *frame, const Theme *theme, Box list) {
    const View *view = &app.left.view;
    size_t name = name_row();
    bool added = has_new_name();
    size_t current = current_row();
    size_t under = SIZE_MAX;

    // Rows may have moved under a mouse that didn't.
    if (sidebar.has_mouse && !drop_folder() && !has_panel() && !has_menu() && !over_sidebar_edge(sidebar.x, sidebar.y)) {
        row_at(sidebar.x, sidebar.y, &under);
    }

    draw_drop_folder(frame, theme, list);

    // One more, for the space above the first row.
    for (size_t i = sidebar.scroll < 1 ? 0 : (size_t)sidebar.scroll - 1; i < sidebar.tree.count + added; i++) {
        double top = row_top(i);
        size_t index = i - (added && i > name);

        if (top >= (double)(list.y + list.height)) {
            break;
        }

        if (i == name) {
            bool open = !added && sidebar.tree.rows[i].open;
            draw_name(frame, view, theme, view_snap(view, top), list.width, name_depth(), open);
            continue;
        }

        const TreeRow *row = &sidebar.tree.rows[index];
        FileRow shown = {.name = name_of(row->path),
                         .depth = row->depth,
                         .folder = row->folder,
                         .open = row->open,
                         .current = index == current,
                         .under_mouse = index == under,
                         .selected = row->selected,
                         .ignored = row->ignored,
                         .state = row->state};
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
}

void stop_sidebar(void) {
    platform_unwatch(sidebar.watch);
    stop_git_watch();
    git_folders_forget();
    tree_free(&sidebar.tree);
    free(sidebar.found_for);
    free(sidebar.cursor);
    free(sidebar.anchor);
    cancel_name();
    close_menu();
    forget_changes();
    forget_copies();
    memset(&sidebar, 0, sizeof sidebar);
    question.outdated = question.running;
}
