#include "mouse.h"

#include "actions/commanding.h"
#include "app.h"
#include "blinking.h"
#include "documents/choosing.h"
#include "documents/old_lines.h"
#include "documents/tabs.h"
#include "editor/text/walk.h"
#include "language/definitions.h"
#include "language/information.h"
#include "language/linking.h"
#include "language/suggesting.h"
#include "notice.h"
#include "searching.h"
#include "sidebar/dragging.h"
#include "sidebar/menu.h"
#include "sidebar/naming.h"
#include "sidebar/sidebar.h"
#include "typing.h"
#include "view/scroll.h"

#include <math.h>
#include <string.h>

#define HOVER_SECONDS 0.4
#define POPUP_ROW_SECONDS 0.05

typedef enum {
    DRAG_NONE,
    DRAG_TEXT,
    DRAG_FIELD,
    DRAG_FILES,
    DRAG_NAME,
    DRAG_PANEL,
    DRAG_POPUP,
    DRAG_SCROLLBAR,
    DRAG_SIDEBAR,
    DRAG_TAB,
} Drag;

static struct {
    float x;
    float y;
    bool inside;
    bool command; // Command is held down.
    double moved;
    bool hover_ticking;
    bool clicked; // True until the mouse has left the place of the click.
    float clicked_x;
    float clicked_y;
    float rows_scrolled;

    Drag drag;
    float drag_x;
    float drag_y;
    float drag_offset;
    int clicks;
    Match origin;
    uint64_t revision; // The revision of the text that the drag began in.
    bool drag_ticking;
} mouse;

// Nobody who clicks is waiting for information, and a hand is never quite still.
static void keep_quiet(float x, float y) {
    mouse.clicked = true;
    mouse.clicked_x = x;
    mouse.clicked_y = y;
}

static void hover_tick(void *unused) {
    (void)unused;
    double left = mouse.moved + HOVER_SECONDS - platform_time();
    mouse.hover_ticking = left > 0;

    if (left > 0) {
        platform_after(left, hover_tick, NULL);
        return;
    }

    size_t offset;

    if (is_active() && !has_panel() && !has_menu() && !current_listing() && !mouse.clicked && !over_restore(mouse.x, mouse.y) && !popup_blocks(mouse.x, mouse.y) && !is_asking() && !suggestions_visible() &&
        mouse.drag == DRAG_NONE && !over_notice(mouse.x, mouse.y) && !over_find_bar(mouse.x, mouse.y) &&
        character_at(mouse.x, mouse.y, &offset)) {
        describe_at(offset, true);
    }
}

// The bars beside changed lines are right at the edge of the sidebar.
static bool over_edge(float x, float y) {
    return over_sidebar_edge(x, y) && !over_change(x, y);
}

bool app_over_text(float x, float y) {
    if (has_panel()) {
        return over_panel_field(x, y);
    }

    if (has_menu()) {
        return false;
    }

    if (over_popup(x, y) || over_name(x, y)) {
        return true;
    }

    if (over_notice(x, y)) {
        return false;
    }

    if (!current_tab() || over_suggestions(x, y) || over_sidebar(x, y) || over_edge(x, y)) {
        return false;
    }

    const Side *side = &app.left;

    return over_find_bar(x, y) || (!current_listing() && !over_change(x, y) && !over_restore(x, y) && y >= side->y && x - side->x < side->view.width - SCROLLBAR_WIDTH);
}

bool app_over_edge(float x, float y) {
    return over_edge(x, y) && !has_panel() && !has_menu() && !over_popup(x, y) && !over_suggestions(x, y);
}

static Match unit_at(size_t offset, int clicks) {
    const Buffer *buffer = app.left.editor.buffer;
    Match unit = {offset, offset};

    if (clicks == 2) {
        walk_word(buffer, offset, &unit.start, &unit.end);
    } else if (clicks >= 3) {
        size_t line = buffer_line_at(buffer, offset);
        unit.start = buffer_line_start(buffer, line);
        unit.end = line + 1 < buffer_line_count(buffer) ? buffer_line_start(buffer, line + 1) : buffer_length(buffer);
    }

    return unit;
}

// A place in the old text means nothing after a change.
static bool still_drags_text(void) {
    if (mouse.drag == DRAG_TEXT && app.left.editor.revision != mouse.revision) {
        mouse.drag = DRAG_NONE;
    }

    return mouse.drag == DRAG_TEXT;
}

static void drag_text(void) {
    Match unit = unit_at(view_offset_at(&app.left.view, &app.left.editor, mouse.drag_x - app.left.x,
                                      mouse.drag_y - app.left.y), mouse.clicks);

    if (unit.start < mouse.origin.start) {
        editor_select(&app.left.editor, mouse.origin.end, unit.start);
    } else {
        editor_select(&app.left.editor, mouse.origin.start, unit.end);
    }
}

static void drag_tick(void *unused) {
    (void)unused;
    mouse.drag_ticking = false;

    if (mouse.drag == DRAG_POPUP && side_of_popup(mouse.drag_y) != 0) {
        scroll_popup(side_of_popup(mouse.drag_y));
        drag_in_popup(mouse.drag_x, mouse.drag_y);
        mouse.drag_ticking = true;
        platform_after(POPUP_ROW_SECONDS, drag_tick, NULL);
        return;
    }

    if (mouse.drag == DRAG_TAB || mouse.drag == DRAG_FILES) {
        if (mouse.drag == DRAG_TAB ? scroll_dragged_tab() : keep_dragging_files()) {
            mouse.drag_ticking = true;
            platform_after(1.0 / 60, drag_tick, NULL);
        }
        return;
    }

    float y = mouse.drag_y - app.left.y;
    float height = app.left.view.height;
    float over = y < 0 ? y : y > height ? y - height : 0;

    if (!still_drags_text() || over == 0) {
        return;
    }

    scroll_by(&app.left.view, &app.left.editor, 0, (double)over * 0.3);
    drag_text();
    platform_redraw();
    mouse.drag_ticking = true;
    platform_after(1.0 / 60, drag_tick, NULL);
}

static bool press_beside_text(float x, float y, bool extend) {
    if (over_edge(x, y)) {
        mouse.drag = DRAG_SIDEBAR;
        mouse.drag_offset = x - sidebar_space();
        return true;
    }

    if (!over_sidebar(x, y)) {
        return false;
    }

    if (extend) {
        extend_in_sidebar(x, y);
    } else if (press_sidebar(x, y)) {
        mouse.drag = DRAG_FILES;
    }

    return true;
}

static bool over_scroll_bar(float x, float y) {
    if (!current_tab() || has_panel() || has_menu() || over_popup(x, y) || over_suggestions(x, y) ||
        over_notice(x, y) || over_find_bar(x, y) || y < app.left.y) {
        return false;
    }

    Box handle = scroll_handle(&app.left.view, &app.left.editor);

    return handle.height > 0 && x - app.left.x >= handle.x;
}

void app_mouse_down(float x, float y, int clicks, bool extend) {
    if (!over_scroll_bar(x, y) && !app_over_edge(x, y)) {
        forget_definition();
    }

    if (over_panel_field(x, y)) {
        mouse.drag = DRAG_PANEL;
        click_panel_field(x, clicks, extend);
        return;
    }

    if (has_panel()) {
        keep_quiet(x, y);

        if (select_in_panel(x, y)) {
            run_selected();
        } else {
            close_panel();
        }

        return;
    }

    if (has_menu()) {
        keep_quiet(x, y);
        click_menu(x, y);
        return;
    }

    if (over_name(x, y)) {
        mouse.drag = DRAG_NAME;
        click_name(x, clicks, extend);
        return;
    }

    if (is_naming()) {
        cancel_name();

        // The rows may have moved since the click.
        if (over_sidebar(x, y)) {
            return;
        }
    }

    if (over_notice(x, y)) {
        keep_quiet(x, y);
        click_notice();
        return;
    }

    if (!current_tab()) {
        press_beside_text(x, y, extend);
        return;
    }

    if (over_popup(x, y)) {
        mouse.drag = DRAG_POPUP;
        click_popup(x, y, clicks, extend);
        return;
    }

    keep_quiet(x, y);

    leave_link();
    close_popup();

    if (over_suggestions(x, y)) {
        uint64_t before = app.left.editor.revision;
        click_suggestion(y);
        refresh(before);
        return;
    }

    close_suggestions();

    if (press_beside_text(x, y, extend)) {
        return;
    }

    leave_rows();

    if (over_tab_bar(x, y)) {
        if (click_tab_bar(x)) {
            mouse.drag = DRAG_TAB;
        }
        return;
    }

    mouse.drag_x = x;
    mouse.drag_y = y;

    if (over_find_bar(x, y)) {
        mouse.drag = DRAG_FIELD;
        click_find_field(x, clicks, extend);
        refresh(app.left.editor.revision);
        return;
    }

    float left = x - app.left.x;
    float top = y - app.left.y;

    if (top < 0) {
        return;
    }

    if (over_scroll_bar(x, y)) {
        Box handle = scroll_handle(&app.left.view, &app.left.editor);
        mouse.drag = DRAG_SCROLLBAR;
        mouse.drag_offset = inside(handle, left, top) ? top - handle.y : handle.height / 2;
        app_mouse_drag(x, y);
        return;
    }

    leave_find_field();

    if (current_listing()) {
        click_listed(x, y);
        return;
    }

    if (over_restore(x, y)) {
        click_restore();
        return;
    }

    if (over_change(x, y)) {
        // The second click of two would undo the first.
        if (clicks == 1) {
            click_change(x, y);
        }

        return;
    }

    mouse.drag = DRAG_TEXT;
    mouse.clicks = clicks;
    mouse.revision = app.left.editor.revision;
    mouse.origin = unit_at(view_offset_at(&app.left.view, &app.left.editor, left, top), clicks);

    if (extend) {
        size_t anchor = app.left.editor.selections[0].anchor;
        mouse.origin = (Match){anchor, anchor};
        drag_text();
    } else {
        editor_select(&app.left.editor, mouse.origin.start, mouse.origin.end);
    }

    refresh(app.left.editor.revision);
}

void app_right_click(float x, float y) {
    forget_definition();

    if (has_panel()) {
        return;
    }

    stop_dragging();
    close_menu();
    cancel_name();

    if (over_sidebar(x, y) && !over_notice(x, y)) {
        keep_quiet(x, y);
        leave_link();
        close_popup();
        close_suggestions();
        open_sidebar_menu(x, y);
    }
}

void app_follow(float x, float y) {
    forget_definition();

    if (has_menu() || is_naming()) {
        app_mouse_down(x, y, 1, false);
        return;
    }

    if (over_sidebar(x, y) && !over_edge(x, y) && !has_panel()) {
        keep_quiet(x, y);
        toggle_in_sidebar(x, y);
        return;
    }

    if (has_panel() || over_find_bar(x, y) || over_popup(x, y) || !app_over_text(x, y)) {
        app_mouse_down(x, y, 1, false);
        return;
    }

    keep_quiet(x, y);
    close_popup();
    close_suggestions();
    size_t offset;
    Match place;

    // Servers take what is next to a name for the name itself.
    if (character_at(x, y, &offset) && link_around(offset, &place)) {
        leave_find_field();

        if (!follow_link(offset)) {
            define_at(offset, offset);
        }
    }
}

void app_mouse_drag(float x, float y) {
    mouse.drag_x = x;
    mouse.drag_y = y;
    keep_quiet(x, y);

    switch (mouse.drag) {
    case DRAG_NONE:
        return;
    case DRAG_SCROLLBAR:
        scroll_drag(&app.left.view, &app.left.editor, y - app.left.y - mouse.drag_offset);
        break;
    case DRAG_PANEL:
        drag_in_panel_field(x);
        return;
    case DRAG_NAME:
        drag_in_name(x);
        return;
    case DRAG_SIDEBAR:
        drag_sidebar_edge(x - mouse.drag_offset);
        return;
    case DRAG_TAB:
    case DRAG_FILES:
        if (mouse.drag == DRAG_TAB) {
            drag_tab(x, y);
        } else {
            drag_files(x, y);
        }

        if (!mouse.drag_ticking) {
            mouse.drag_ticking = true;
            platform_after(1.0 / 60, drag_tick, NULL);
        }
        return;
    case DRAG_POPUP:
        drag_in_popup(x, y);

        if (!mouse.drag_ticking && side_of_popup(y) != 0) {
            mouse.drag_ticking = true;
            platform_after(POPUP_ROW_SECONDS, drag_tick, NULL);
        }
        return;
    case DRAG_FIELD:
        drag_in_find_field(x);
        break;
    case DRAG_TEXT:
        if (!still_drags_text()) {
            return;
        }

        forget_definition();
        drag_text();

        if (!mouse.drag_ticking && (y < app.left.y || y > app.left.y + app.left.view.height)) {
            mouse.drag_ticking = true;
            platform_after(1.0 / 60, drag_tick, NULL);
        }
        break;
    }

    refresh(app.left.editor.revision);
}

void app_mouse_up(void) {
    if (mouse.drag == DRAG_TAB) {
        drop_tab(true);
    }

    bool files = mouse.drag == DRAG_FILES;
    mouse.drag = DRAG_NONE;

    if (files) {
        release_files();
    }
}

bool cancel_drag(void) {
    if (mouse.drag == DRAG_FILES) {
        mouse.drag = DRAG_NONE;
        return cancel_files();
    }

    if (mouse.drag != DRAG_TAB) {
        return false;
    }

    mouse.drag = DRAG_NONE;

    return drop_tab(false);
}

void stop_dragging(void) {
    cancel_drag();
    mouse.drag = DRAG_NONE;
}

static void update_link(void) {
    float x = mouse.x;
    float y = mouse.y;
    size_t offset;
    bool may_link = mouse.command && mouse.inside && mouse.drag == DRAG_NONE && !has_panel() && !has_menu() && !over_popup(x, y);

    if (may_link && app_over_text(x, y) && !over_find_bar(x, y) && character_at(x, y, &offset)) {
        point_at_link(offset);
    } else {
        leave_link();
    }
}

void app_hold_command(bool held) {
    if (held != mouse.command) {
        mouse.command = held;
        update_link();
    }
}

static bool over_document(void) {
    float x = mouse.x;
    float y = mouse.y;

    return mouse.inside && mouse.drag == DRAG_NONE && !has_panel() && !has_menu() && !over_popup(x, y) &&
           !over_suggestions(x, y) && !over_notice(x, y) && !over_find_bar(x, y) && !over_sidebar(x, y) &&
           !over_edge(x, y);
}

bool app_over_link(void) {
    bool button = over_change(mouse.x, mouse.y) || over_restore(mouse.x, mouse.y);

    return visible_link() || (button && over_document());
}

static void update_restore(void) {
    point_at_restore(over_restore(mouse.x, mouse.y) && over_document());
}

// While something is searched for, the match stays selected.
static void point_in_listing(void) {
    bool may_select = mouse.inside && mouse.drag == DRAG_NONE && !has_panel() && !has_menu() && !is_finding();

    if (current_listing() && may_select && !over_popup(mouse.x, mouse.y)) {
        select_listed_at(mouse.x, mouse.y);
    }
}

void app_mouse_move(float x, float y) {
    // No button is down, so its release went elsewhere, such as to a dialog.
    cancel_drag();
    mouse.x = x;
    mouse.y = y;
    mouse.inside = true;
    mouse.moved = platform_time();
    float far = app.left.view.font.line_height;
    mouse.clicked &= fabsf(x - mouse.clicked_x) < far && fabsf(y - mouse.clicked_y) < far;
    move_over_tabs(x, y);
    move_over_sidebar(x, y);
    move_over_notice(x, y);
    move_near_popup(x, y);
    update_link();
    update_restore();
    point_in_listing();
    select_in_panel(x, y);
    select_in_menu(x, y);

    if (!mouse.hover_ticking) {
        mouse.hover_ticking = true;
        platform_after(HOVER_SECONDS, hover_tick, NULL);
    }
}

void app_mouse_leave(void) {
    mouse.inside = false;
    mouse.command = false;
    point_at_restore(false);
    leave_link();
    leave_tabs();
    leave_sidebar();
    leave_notice();
}

static long scrolled_rows(float y) {
    mouse.rows_scrolled += y;
    long rows = (long)(mouse.rows_scrolled / app.left.view.font.line_height);
    mouse.rows_scrolled -= (float)rows * app.left.view.font.line_height;

    return rows;
}

void app_scroll(float x, float y) {
    if (has_panel() || has_menu()) {
        return;
    }

    if (over_popup(mouse.x, mouse.y)) {
        scroll_popup(scrolled_rows(y));
        return;
    }

    if (over_sidebar(mouse.x, mouse.y)) {
        scroll_sidebar(y);
        return;
    }

    if (over_tab_bar(mouse.x, mouse.y)) {
        scroll_tab_bar(x + y);
        return;
    }

    close_popup();

    if (over_suggestions(mouse.x, mouse.y)) {
        scroll_suggestions(scrolled_rows(y));
        return;
    }

    close_suggestions();
    scroll_by(&app.left.view, &app.left.editor, (double)x, (double)y);
    update_link();
    update_restore();
    point_in_listing();
    platform_redraw();
}

void stop_mouse(void) {
    memset(&mouse, 0, sizeof mouse);
}
