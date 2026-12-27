#include "menu.h"

#include "words.h"

#include <math.h>
#include <string.h>

static const float side = 12;
static const float edge = 4;
static const float margin = 4;
static const float divider = 9;

static float row_height(const View *view) {
    return ceilf(view->font.line_height) + 4;
}

static float row_top(const View *view, const Menu *menu, size_t row) {
    float top = edge;

    for (size_t i = 0; i < row; i++) {
        top += row_height(view) + (i + 1 < menu->count && menu->rows[i + 1].divided ? divider : 0);
    }

    return top;
}

Box menu_box(const View *view, const Menu *menu) {
    size_t columns = 0;

    for (size_t i = 0; i < menu->count; i++) {
        size_t own = count_columns(menu->rows[i].name, 100);
        columns = own > columns ? own : columns;
    }

    float width = ceilf((float)columns * view->font.cell_width) + 4 * side;
    float height = row_top(view, menu, menu->count - 1) + row_height(view) + edge;
    float left = fmaxf(0, fminf(menu->x, view->width - margin - width));
    float room = view->height - margin - height;
    float top = menu->y;

    if (top > room) {
        top = fmaxf(margin, menu->y - height);
        top = top > room ? fmaxf(margin, room) : top;
    }

    // In a window that is lower than the menu, the selected row has to stay in sight.
    if (room < margin && menu->selected < menu->count) {
        float bottom = row_top(view, menu, menu->selected) + row_height(view) + edge;
        top = fminf(margin, view->height - margin - bottom);
    }

    return (Box){view_snap(view, (double)left), view_snap(view, (double)top), width, height};
}

bool menu_row_at(const View *view, const Menu *menu, float x, float y, size_t *row) {
    Box box = menu_box(view, menu);

    if (x < box.x || x >= box.x + box.width) {
        return false;
    }

    for (size_t i = 0; i < menu->count; i++) {
        float top = box.y + row_top(view, menu, i);

        if (y >= top && y < top + row_height(view)) {
            *row = i;
            return true;
        }
    }

    return false;
}

void draw_menu(Frame *frame, const View *view, const Theme *theme, const Menu *menu) {
    Box box = menu_box(view, menu);
    frame_rectangle(frame, box.x - 1, box.y - 1, box.width + 2, box.height + 2, theme->border);
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);

    for (size_t i = 0; i < menu->count; i++) {
        const MenuRow *row = &menu->rows[i];
        float y = box.y + row_top(view, menu, i);

        if (row->divided) {
            frame_rectangle(frame, box.x, view_snap(view, (double)(y - divider / 2)), box.width, 1, theme->border);
        }

        if (i == menu->selected && row->enabled) {
            frame_rectangle(frame, box.x, y, box.width, row_height(view), theme->selection);
        }

        draw_words(frame, view, box.x + side, y + 2, row->name, strlen(row->name), row->enabled ? theme->text : theme->muted);
    }
}
