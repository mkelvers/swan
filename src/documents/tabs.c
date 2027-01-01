#include "tabs.h"

#include "blinking.h"
#include "editor/text/allocate.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/suggesting.h"
#include "language/uses.h"
#include "mouse.h"
#include "opening.h"
#include "paths.h"
#include "recovering.h"
#include "searching.h"
#include "starting.h"

#include <string.h>

static struct {
    Tab **list;
    size_t count;
    size_t current;
    uint64_t last_id;
    bool keeps_stamps;
    uint64_t round;
} tabs;

size_t tab_count(void) {
    return tabs.count;
}

Tab *tab_at(size_t index) {
    return tabs.list[index];
}

Tab *current_tab(void) {
    return tabs.count > 0 ? tabs.list[tabs.current] : NULL;
}

Listing *current_listing(void) {
    return tabs.count > 0 ? current_tab()->listing : NULL;
}

Tab *tab_with(uint64_t id) {
    for (size_t i = 0; i < tabs.count; i++) {
        if (tabs.list[i]->id == id) {
            return tabs.list[i];
        }
    }

    return NULL;
}

bool keep_stamps(bool keep) {
    bool kept = tabs.keeps_stamps;
    tabs.keeps_stamps = keep;
    tabs.round++;

    return kept;
}

static bool may_have(Tab *tab, FileStamp stamp) {
    if (!exists(stamp)) {
        return false;
    }

    // A save gives the file another number, and can do that at any moment.
    if (tab->save || tab->asked_in != tabs.round) {
        tab->file = platform_stamp(side_of(tab)->path).file;
        tab->asked_in = tabs.round;
    }

    return tab->file == stamp.file;
}

static bool leads_to(Tab *tab, const char *path, FileStamp stamp) {
    const char *own = side_of(tab)->path;

    if (exists(stamp)) {
        return may_have(tab, stamp) && same_stamp(stamp, platform_stamp(own));
    }

    return would_be_same(own, path) && !exists(platform_stamp(own));
}

Tab *tab_of(const char *path) {
    FileStamp stamp = platform_stamp(path);
    tabs.round += !tabs.keeps_stamps;

    for (size_t i = 0; i < tabs.count; i++) {
        const char *own = side_of(tabs.list[i])->path;

        if (own && (strcmp(own, path) == 0 || leads_to(tabs.list[i], path, stamp))) {
            return tabs.list[i];
        }
    }

    return NULL;
}

Side *side_of(Tab *tab) {
    return tab == current_tab() ? &app.left : &tab->side;
}

const char *display_name(Tab *tab) {
    const char *path = side_of(tab)->path;

    if (tab->listing) {
        return listing_name(tab->listing);
    }

    return path ? name_of(path) : "Untitled";
}

bool is_modified(Tab *tab) {
    return side_of(tab)->editor.revision != tab->saved;
}

bool is_being_saved(const Tab *tab) {
    return tab->save || tab->save_waits;
}

static size_t index_of(const Tab *tab) {
    size_t index = 0;

    while (tabs.list[index] != tab) {
        index++;
    }

    return index;
}

static void leave_left(void) {
    point_at_restore(false);
    leave_link();
    leave_definition();
    clear_uses();
    close_suggestions();
    close_popup();
    stop_dragging();
    editor_compose(&app.left.editor, "", 0, 0);
}

static void clear_left(void) {
    Side empty = {.view = app.left.view};
    empty.view.scroll_x = 0;
    empty.view.scroll_y = 0;
    empty.view.widest = 0;
    empty.view.highest_number = 0;
    empty.view.gap_rows = 0;
    empty.view.dots_at_end = false;
    editor_open(&empty.editor, NULL, 0);
    app.left = empty;
}

static void free_side(Side *side) {
    syntax_close(side->syntax);
    editor_close(&side->editor);
    free(side->path);
    *side = (Side){.view = side->view};
}

static void fit_view(View *view, const View *window) {
    double line = view->scroll_y / (double)view->font.line_height;
    bool same_font = view->font.line_height == window->font.line_height;
    View fitted = *window;
    fitted.scroll_x = same_font ? view->scroll_x : 0;
    fitted.scroll_y = line * (double)window->font.line_height;
    fitted.highest_number = view->highest_number;
    fitted.gap_line = view->gap_line;
    fitted.gap_rows = view->gap_rows;
    fitted.dots_at_end = view->dots_at_end;
    fitted.widest = same_font ? view->widest : 0;
    *view = fitted;
}

static void bring_back(size_t index) {
    View window = app.left.view;
    tabs.current = index;
    Tab *tab = tabs.list[index];
    app.left = tab->side;
    tab->side = (Side){0};
    fit_view(&app.left.view, &window);
    place_sides();
    show_language();
    find_starts_at(selection_start(&app.left.editor.selections[0]));
    update_uses();
    set_typing(false);
    update_title();
    restart_blink();
    platform_redraw();
    reload_if_changed();
}

static void show_nothing(void) {
    server_close(app.server);
    app.server = NULL;

    close_find();
    place_sides();
    set_typing(false);
    update_start();
    update_title();
    platform_redraw();
}

void add_tab(void) {
    leave_left();
    size_t index = 0;

    if (tabs.count > 0) {
        current_tab()->side = app.left;
        index = tabs.current + 1;
    } else {
        free_side(&app.left);
    }

    clear_left();
    Tab *tab = allocate(sizeof *tab);
    *tab = (Tab){.id = ++tabs.last_id, .saved = app.left.editor.revision};
    tabs.list = reallocate(tabs.list, (tabs.count + 1) * sizeof(Tab *));
    memmove(tabs.list + index + 1, tabs.list + index, (tabs.count - index) * sizeof(Tab *));
    tabs.list[index] = tab;
    tabs.count++;
    tabs.current = index;
    place_sides();
    update_start();
}

void show_tab(Tab *tab) {
    if (tab != current_tab()) {
        leave_left();
        current_tab()->side = app.left;
        bring_back(index_of(tab));
    }
}

void move_current_tab(size_t index) {
    Tab *tab = current_tab();
    size_t after = tabs.count - tabs.current - 1;
    memmove(tabs.list + tabs.current, tabs.list + tabs.current + 1, after * sizeof(Tab *));
    memmove(tabs.list + index + 1, tabs.list + index, (tabs.count - 1 - index) * sizeof(Tab *));
    tabs.list[index] = tab;
    tabs.current = index;
}

void remove_tab(Tab *tab) {
    size_t index = index_of(tab);
    bool current = tab == current_tab();
    forget_recovery(tab);

    if (current) {
        leave_left();
        free_side(&app.left);
    } else {
        free_side(&tab->side);
    }

    listing_free(tab->listing);
    old_lines_free(tab->old_lines);
    free(tab);
    tabs.count--;
    memmove(tabs.list + index, tabs.list + index + 1, (tabs.count - index) * sizeof(Tab *));

    if (!current) {
        tabs.current -= index < tabs.current;
        close_unneeded_server();
    } else if (tabs.count > 0) {
        bring_back(index < tabs.count ? index : tabs.count - 1);
    } else {
        tabs.current = 0;
        clear_left();
        show_nothing();
    }
}

void remove_all_tabs(void) {
    while (tabs.count > 0) {
        // The current tab goes last, so that no other one has to come back first.
        remove_tab(tabs.list[tabs.count > 1 && tabs.current == 0 ? 1 : 0]);
    }

    forget_visits();
    show_nothing();
}

void stop_tabs(void) {
    for (size_t i = 0; i < tabs.count; i++) {
        Tab *tab = tabs.list[i];

        if (tab != current_tab()) {
            free_side(&tab->side);
        }

        free(tab->recovery_path);
    }

    for (size_t i = 0; i < tabs.count; i++) {
        listing_free(tabs.list[i]->listing);
        old_lines_free(tabs.list[i]->old_lines);
        free(tabs.list[i]);
    }

    free(tabs.list);
    memset(&tabs, 0, sizeof tabs);
}
