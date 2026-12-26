#include "file_list.h"

#include "words.h"

#include <math.h>

enum { INDENT_COLUMNS = 2, SHORTEST_NAME = 8 };

// The same as in the headers.
static const float across = 12;

float file_row_height(const View *view) {
    return ceilf(view->font.line_height) + 4;
}

void draw_file_list(Frame *frame, const Theme *theme, float width, float height) {
    frame_rectangle(frame, 0, 0, width, height, theme->raised);
    frame_rectangle(frame, width - 1, 0, 1, height, theme->border);
}

void draw_file_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row) {
    float cell = view->font.cell_width;
    float height = file_row_height(view);
    float room = floorf((width - 2 * across) / cell);
    // Names that are very deep stay in sight.
    float indent = fmaxf(0, fminf((float)(INDENT_COLUMNS * row.depth), room - SHORTEST_NAME));

    // It covers the line beside the list, so that the current file and its text are one surface.
    if (row.current) {
        frame_rectangle(frame, 0, y, width, height, theme->background);
    } else if (row.under_mouse) {
        frame_rectangle(frame, 0, y, width - 1, height, (theme->border & 0xFFFFFF00) | 0x80);
    }

    bool bright = row.folder || row.current || row.under_mouse;
    size_t limit = room > indent ? (size_t)(room - indent) : 0;
    draw_words(frame, view, across + indent * cell, y + 2, row.name, limit, bright ? theme->text : theme->muted);
}

void draw_file_scroll(Frame *frame, const View *view, const Theme *theme, Box list, float above, float visible) {
    float height = fminf(list.height, fmaxf(28, list.height * visible));
    float y = list.y + (list.height - height) * (visible < 1 ? above / (1 - visible) : 0);
    frame_rectangle(frame, list.x + list.width - 5, view_snap(view, (double)y), 3, view_snap(view, (double)height),
                    theme->scrollbar);
}
