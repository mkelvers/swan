#include "tab_bar.h"

#include "draw.h"
#include "words.h"

#include <math.h>

enum { NAME_COLUMNS = 40 };

float tab_bar_height(const View *view) {
    return ceilf(view->font.line_height) + 11;
}

// The same on both sides of the name, so that it stays in the middle whether or not the × shows.
static float around_name(const View *view) {
    return ceilf(view->font.cell_width) + 14;
}

float tab_width(const View *view, const char *name) {
    size_t columns = count_columns(name, NAME_COLUMNS);

    return ceilf((float)columns * view->font.cell_width) + 2 * around_name(view);
}

bool on_tab_close(const View *view, float width, float x) {
    return x >= width - around_name(view) && x < width;
}

void draw_tab_bar(Frame *frame, const View *view, const Theme *theme, float width) {
    float height = tab_bar_height(view);
    frame_rectangle(frame, 0, 0, width, height, theme->raised);
    frame_rectangle(frame, 0, height - 1, width, 1, theme->border);
}

void draw_tab(Frame *frame, const View *view, const Theme *theme, float x, const char *name, TabState state) {
    const float y = 5;
    float around = around_name(view);
    float width = tab_width(view, name);
    float height = tab_bar_height(view);

    // It covers the line below the bar, so that the current tab and its text are one surface.
    if (state.current) {
        frame_rectangle(frame, x, 0, width, height, theme->background);
    }

    frame_rectangle(frame, x + width - 1, 0, 1, height, theme->border);

    // The tab before it may not end where it begins.
    if (state.dragged) {
        frame_rectangle(frame, x - 1, 0, 1, height, theme->border);
    }

    bool bright = state.current || state.under_mouse;
    draw_words(frame, view, x + around, y, name, NAME_COLUMNS, bright ? theme->text : theme->muted);

    if (state.under_mouse) {
        float left = view_snap(view, (double)(x + width - (around + view->font.cell_width) / 2));
        draw_words(frame, view, left, y, "×", 1, state.close_under_mouse ? theme->text : theme->muted);
    }
}
