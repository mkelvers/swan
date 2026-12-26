#include "panel.h"

#include "draw.h"
#include "words.h"

#include <math.h>

// Three times as wide as the swan on the start view, which is in the middle of the window too.
#define PANEL_WIDTH 585
#define PANEL_MARGIN 24
#define PANEL_PADDING 16
#define ROW_PADDING 8

static float field_height(const View *view) {
    return view->font.line_height + 2 * PANEL_PADDING;
}

static float row_height(const View *view) {
    return view->font.line_height + 2 * ROW_PADDING;
}

Box panel_box(const View *view, size_t rows) {
    float width = fmaxf(fminf(PANEL_WIDTH, view->width - 2 * PANEL_MARGIN), 2 * PANEL_PADDING);
    float left = view_snap(view, (double)((view->width - width) / 2));

    return (Box){left, PANEL_MARGIN, width, field_height(view) + (float)rows * row_height(view)};
}

size_t panel_row_limit(const View *view) {
    float rows = (view->height - panel_box(view, 0).height - 2 * PANEL_MARGIN) / row_height(view);

    return rows < 1 ? 1 : rows > PANEL_ROW_LIMIT ? PANEL_ROW_LIMIT : (size_t)rows;
}

size_t panel_row_at(const View *view, float y) {
    float row = (y - PANEL_MARGIN - field_height(view)) / row_height(view);

    return row < 0 ? 0 : (size_t)row;
}

Box panel_text_box(const View *view) {
    Box box = panel_box(view, 0);

    return (Box){box.x + PANEL_PADDING, box.y + PANEL_PADDING, box.width - 2 * PANEL_PADDING,
                 view->font.line_height};
}

void draw_panel(Frame *frame, const View *view, const Editor *field, const Theme *theme, PanelRows rows,
                bool cursor_visible) {
    Box box = panel_box(view, rows.count);
    Box text = panel_text_box(view);
    size_t room = (size_t)(text.width / view->font.cell_width);
    frame_rectangle(frame, box.x, box.y, box.width, box.height, theme->raised);
    draw_field(frame, view, field, theme, text, "Execute a command", cursor_visible);

    for (size_t i = 0; i < rows.count; i++) {
        float y = box.y + field_height(view) + (float)i * row_height(view);

        if (i == rows.selected) {
            uint32_t faint = (theme->border & 0xFFFFFF00) | 0x80;
            frame_rectangle(frame, box.x, y, box.width, row_height(view), faint);
        }

        draw_words(frame, view, text.x, y + ROW_PADDING, rows.names[i], room, theme->text);
    }
}
