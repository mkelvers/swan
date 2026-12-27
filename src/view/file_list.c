#include "file_list.h"

#include "file_icons.h"
#include "words.h"

#include <math.h>

enum { INDENT_COLUMNS = 2, ICON_COLUMNS = 2, NAME_COLUMN = 3, SHORTEST_NAME = 8 };

// The same as in the headers.
static const float across = 12;
// Solid shapes look bolder than the names beside them in the same color.
static const uint32_t icon_opacity = 0x9E;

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
    float indent = fmaxf(0, fminf((float)(INDENT_COLUMNS * row.depth), room - NAME_COLUMN - SHORTEST_NAME));

    // It covers the line beside the list, so that the current file and its text are one surface.
    if (row.current) {
        frame_rectangle(frame, 0, y, width, height, theme->background);
    } else if (row.under_mouse) {
        frame_rectangle(frame, 0, y, width - 1, height, (theme->border & 0xFFFFFF00) | 0x80);
    }

    uint32_t color = row.ignored                      ? theme->muted
                     : row.current || row.under_mouse ? theme->text
                                                      : theme->file;
    const char *icon = row.folder ? row.open ? "arrow_down.svg" : "arrow_right.svg" : file_icon(row.name);
    uint32_t icon_color = row.folder ? color : (color & 0xFFFFFF00) | icon_opacity;
    float x = across + indent * cell;
    float used = indent + NAME_COLUMN;
    frame_icon(frame, view_snap(view, (double)x), y + 2, ICON_COLUMNS * cell, view->font.line_height, icon_color,
               icon);
    draw_words(frame, view, across + used * cell, y + 2, row.name, room > used ? (size_t)(room - used) : 0, color);
}

void draw_file_scroll(Frame *frame, const View *view, const Theme *theme, Box list, float above, float visible) {
    float height = fminf(list.height, fmaxf(28, list.height * visible));
    float y = list.y + (list.height - height) * (visible < 1 ? above / (1 - visible) : 0);
    frame_rectangle(frame, list.x + list.width - 5, view_snap(view, (double)y), 3, view_snap(view, (double)height),
                    theme->scrollbar);
}
