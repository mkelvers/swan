#include "menu.h"

#include "words.h"

#include <math.h>
#include <string.h>

static const float side = 12;
static const float edge = 4;
static const float margin = 4;

static float row_height(const View *view) {
    return ceilf(view->font.line_height) + 4;
}

static float row_top(const View *view, size_t row) {
    return edge + (float)row * row_height(view);
}

Box menu_box(const View *view, const Menu *menu) {
    size_t columns = 0;

    for (size_t i = 0; i < menu->count; i++) {
        size_t own = count_columns(menu->rows[i].name, 100);
        columns = own > columns ? own : columns;
    }

    float width = ceilf((float)columns * view->font.cell_width) + 4 * side;
    float height = row_top(view, menu->count - 1) + row_height(view) + edge;
    float left = fmaxf(0, fminf(menu->x, view->width - margin - width));
    float room = view->height - margin - height;
    float top = menu->y;

    if (top > room) {
        top = fmaxf(margin, menu->y - height);
        top = top > room ? fmaxf(margin, room) : top;
    }

    // In a window that is lower than the menu, the selected row has to stay in sight.
    if (room < margin && menu->selected < menu->count) {
        float bottom = row_top(view, menu->selected) + row_height(view) + edge;
        top = fminf(margin, view->height - margin - bottom);
    }

    return (Box){view_snap(view, (double)left), view_snap(view, (double)top), width, height};
}

// The first and the last row reach the edges of the menu.
static Box row_box(const View *view, const Menu *menu, Box box, size_t row) {
    float top = row == 0 ? 0 : row_top(view, row);
    float bottom = row + 1 == menu->count ? box.height : row_top(view, row + 1);

    return (Box){box.x, box.y + top, box.width, bottom - top};
}

bool menu_row_at(const View *view, const Menu *menu, float x, float y, size_t *row) {
    Box box = menu_box(view, menu);

    for (size_t i = 0; i < menu->count; i++) {
        Box own = row_box(view, menu, box, i);

        if (x >= own.x && x < own.x + own.width && y >= own.y && y < own.y + own.height) {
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
        float y = box.y + row_top(view, i);

        if (i == menu->selected && row->enabled) {
            Box own = row_box(view, menu, box, i);
            frame_rectangle(frame, own.x, own.y, own.width, own.height, theme->selection);
        }

        draw_words(frame, view, box.x + side, y + 2, row->name, strlen(row->name), row->enabled ? theme->text : theme->muted);
    }
}
