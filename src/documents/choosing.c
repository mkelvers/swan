#include "choosing.h"

#include "actions/commanding.h"
#include "closing.h"
#include "tabs.h"
#include "view/tab_bar.h"

#include <math.h>
#include <string.h>

// A hand is never quite still when it clicks.
#define DRAG_DISTANCE 5.0f
#define EDGE_WIDTH 20.0f
#define SLOWEST_SCROLL 2.0f
#define FASTEST_SCROLL 12.0f

static struct {
    float scroll;
    // The bar follows the current tab only when one of these changes, so that it can be scrolled away from it.
    uint64_t followed;
    size_t count;
    float width;
    float cell;
    bool has_mouse;
    float x;
    float y;
    bool dragging; // The current tab, once the mouse has moved far enough.
    float pressed_x;
    float drag_x;
    float grabbed; // Where in the tab the mouse holds it.
} bar;

static float bar_width(void) {
    return app.width - app.left.x;
}

float tab_bar_space(void) {
    return tab_count() > 0 ? tab_bar_height(&app.left.view) : 0;
}

bool over_tab_bar(float x, float y) {
    return x >= app.left.x && x < app.width && y >= 0 && y < tab_bar_space();
}

static float width_of(Tab *tab) {
    return tab_width(&app.left.view, display_name(tab));
}

static void scroll_to(float scroll) {
    float width = 0;

    for (size_t i = 0; i < tab_count(); i++) {
        width += width_of(tab_at(i));
    }

    bar.scroll = fmaxf(0, fminf(scroll, width - bar_width()));
}

static float left_of_current(void) {
    float left = 0;

    for (size_t i = 0; tab_at(i) != current_tab(); i++) {
        left += width_of(tab_at(i));
    }

    return left;
}

static void follow_current(void) {
    Tab *current = current_tab();
    float cell = app.left.view.font.cell_width;

    if (bar.followed == current->id && bar.count == tab_count() && bar.width == bar_width() && bar.cell == cell) {
        return;
    }

    bar.followed = current->id;
    bar.count = tab_count();
    bar.width = bar_width();
    bar.cell = cell;
    float left = left_of_current();
    float latest = left + width_of(current) - bar_width();
    scroll_to(fminf(left, fmaxf(bar.scroll, latest)));
}

static Tab *tab_under(float x, bool *on_close) {
    float left = app.left.x - bar.scroll;

    for (size_t i = 0; i < tab_count(); i++) {
        float width = width_of(tab_at(i));

        if (x >= left && x < left + width) {
            *on_close = on_tab_close(&app.left.view, width, x - left);
            return tab_at(i);
        }

        left += width;
    }

    return NULL;
}

bool click_tab_bar(float x) {
    bool on_close;
    Tab *tab = tab_under(x, &on_close);

    if (tab && on_close) {
        close_tab(tab);
        return false;
    }

    if (!tab) {
        return false;
    }

    show_tab(tab);
    // This may scroll the tab into view, and it has to be dragged from there.
    follow_current();
    bar.pressed_x = x;
    bar.grabbed = x - app.left.x + bar.scroll - left_of_current();

    return true;
}

// Where the mouse holds the dragged tab, from the left of the bar. It can be outside.
static float held_at(void) {
    return bar.drag_x - app.left.x - bar.grabbed;
}

static bool dragged_fits(void) {
    return width_of(current_tab()) <= bar_width();
}

static float dragged_left(void) {
    float latest = bar_width() - width_of(current_tab());
    float left = dragged_fits() ? fmaxf(0, fminf(held_at(), latest)) : held_at();

    return view_snap(&app.left.view, (double)left);
}

// How far the tab is held past an edge of the bar, which is less than 0 on the left.
static float held_past_edge(void) {
    if (dragged_fits()) {
        return held_at() - dragged_left();
    }

    // The tab itself is always past an edge, so the mouse has to be at one.
    float x = bar.drag_x - app.left.x;

    return x < EDGE_WIDTH ? x - EDGE_WIDTH : fmaxf(0, x - (bar_width() - EDGE_WIDTH));
}

// The place that is nearest to the dragged tab.
static size_t dragged_place(void) {
    float dragged = bar.scroll + dragged_left();
    float left = 0;
    size_t place = 0;

    for (size_t i = 0; i < tab_count(); i++) {
        if (tab_at(i) == current_tab()) {
            continue;
        }

        float width = width_of(tab_at(i));

        if (left + width / 2 > dragged) {
            break;
        }

        left += width;
        place++;
    }

    return place;
}

void drag_tab(float x, float y) {
    bar.drag_x = x;
    bar.dragging |= fabsf(x - bar.pressed_x) >= DRAG_DISTANCE;
    move_over_tabs(x, y);

    if (bar.dragging) {
        platform_redraw();
    }
}

bool scroll_dragged_tab(void) {
    if (!bar.dragging) {
        return false;
    }

    float over = held_past_edge();

    // Less is only the rounding to whole pixels.
    if (fabsf(over) < 1) {
        return false;
    }

    float before = bar.scroll;
    float step = fmaxf(SLOWEST_SCROLL, fminf(fabsf(over) * 0.3f, FASTEST_SCROLL));
    scroll_to(before + copysignf(step, over));

    if (bar.scroll == before) {
        return false;
    }

    platform_redraw();

    return true;
}

bool drop_tab(bool keep) {
    if (!bar.dragging) {
        return false;
    }

    if (keep) {
        move_current_tab(dragged_place());
    }

    bar.dragging = false;
    // It may be partly out of view now.
    bar.followed = 0;
    platform_redraw();

    return true;
}

void scroll_tab_bar(float x) {
    scroll_to(bar.scroll + x);
    platform_redraw();
}

void move_over_tabs(float x, float y) {
    bool was = bar.has_mouse;
    bar.has_mouse = over_tab_bar(x, y);
    bar.x = x;
    bar.y = y;

    if (was || bar.has_mouse) {
        platform_redraw();
    }
}

void leave_tabs(void) {
    move_over_tabs(-1, -1);
}

void draw_tabs(Frame *frame, const Theme *theme) {
    follow_current();
    // Tabs may have closed or grown under a mouse that didn't move.
    bool on_close = false;
    Tab *under = over_tab_bar(bar.x, bar.y) && bar.has_mouse && !bar.dragging && !has_panel() ? tab_under(bar.x, &on_close) : NULL;
    float x = -bar.scroll;
    size_t first = frame->count;
    draw_tab_bar(frame, &app.left.view, theme, bar_width());
    size_t gap = bar.dragging ? dragged_place() : SIZE_MAX;
    size_t place = 0;

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        float width = width_of(tab);

        if (bar.dragging && tab == current_tab()) {
            continue;
        }

        if (place++ == gap) {
            x += width_of(current_tab());
        }

        if (x + width > 0 && x < bar_width()) {
            TabState state = {
                .current = tab == current_tab(),
                .under_mouse = tab == under,
                .close_under_mouse = tab == under && on_close,
            };
            draw_tab(frame, &app.left.view, theme, x, display_name(tab), state);
        }

        x += width;
    }

    if (bar.dragging) {
        TabState state = {.current = true, .dragged = true};
        draw_tab(frame, &app.left.view, theme, dragged_left(), display_name(current_tab()), state);
    }

    frame_move(frame, first, app.left.x, 0);
}

void stop_choosing(void) {
    memset(&bar, 0, sizeof bar);
}
