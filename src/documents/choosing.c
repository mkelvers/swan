#include "choosing.h"

#include "actions/commanding.h"
#include "closing.h"
#include "tabs.h"
#include "view/tab_bar.h"

#include <math.h>
#include <string.h>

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
    float left = 0;

    for (size_t i = 0; tab_at(i) != current; i++) {
        left += width_of(tab_at(i));
    }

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

void click_tab_bar(float x) {
    bool on_close;
    Tab *tab = tab_under(x, &on_close);

    if (tab && on_close) {
        close_tab(tab);
    } else if (tab) {
        show_tab(tab);
        focus_side(&app.left);
    }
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
    Tab *under = over_tab_bar(bar.x, bar.y) && bar.has_mouse && !has_panel() ? tab_under(bar.x, &on_close) : NULL;
    float x = -bar.scroll;
    size_t first = frame->count;
    draw_tab_bar(frame, &app.left.view, theme, bar_width());

    for (size_t i = 0; i < tab_count(); i++) {
        Tab *tab = tab_at(i);
        float width = width_of(tab);

        if (x + width > 0 && x < bar_width()) {
            TabState state = {tab == current_tab(), tab == under, tab == under && on_close};
            draw_tab(frame, &app.left.view, theme, x, display_name(tab), state);
        }

        x += width;
    }

    frame_move(frame, first, app.left.x, 0);
}

void stop_choosing(void) {
    memset(&bar, 0, sizeof bar);
}
