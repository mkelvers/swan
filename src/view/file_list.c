#include "file_list.h"

#include "draw.h"
#include "file_icons.h"
#include "words.h"

#include <math.h>

enum { INDENT_COLUMNS = 2, ICON_COLUMNS = 2, NAME_COLUMN = 3, SHORTEST_NAME = 8 };

// In the same color, solid shapes look bolder than the names beside them.
static const uint32_t icon_opacity = 0x9E;

float file_row_height(const View *view) {
    return ceilf(view->font.line_height) + 4;
}

void draw_file_list(Frame *frame, const Theme *theme, float width, float height) {
    frame_rectangle(frame, 0, 0, width, height, theme->panel);
    frame_rectangle(frame, width - 1, 0, 1, height, theme->border);
}

static float columns_across(const View *view, float width) {
    return floorf((width - 2 * FILE_LIST_SIDE_PADDING) / view->font.cell_width);
}

static float indent_of(const View *view, float width, size_t depth) {
    // Names that are very deep stay in sight.
    return fmaxf(0, fminf((float)(INDENT_COLUMNS * depth), columns_across(view, width) - NAME_COLUMN - SHORTEST_NAME));
}

static void draw_row_icon(Frame *frame, const View *view, float y, float width, FileRow row, uint32_t color) {
    const char *icon = row.folder ? row.open ? "arrow_down.svg" : "arrow_right.svg" : file_icon(row.name);
    uint32_t icon_color = row.folder ? color : (color & 0xFFFFFF00) | icon_opacity;
    float x = FILE_LIST_SIDE_PADDING + indent_of(view, width, row.depth) * view->font.cell_width;
    frame_icon(frame, view_snap(view, (double)x), y + 2, ICON_COLUMNS * view->font.cell_width, view->font.line_height,
               icon_color, icon);
}

Box name_text_box(const View *view, float y, float width, size_t depth) {
    float x = FILE_LIST_SIDE_PADDING + (indent_of(view, width, depth) + NAME_COLUMN) * view->font.cell_width;

    return (Box){x, y + 2, fmaxf(width - FILE_LIST_SIDE_PADDING - x, view->font.cell_width), view->font.line_height};
}

void draw_name_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row,
                   const Editor *field, bool wrong, bool cursor_visible) {
    float height = file_row_height(view);
    Theme own = *theme;
    own.kinds[KIND_TEXT] = wrong ? theme->error : theme->text;
    frame_rectangle(frame, 0, y, width - 1, height, wrong ? theme->error : theme->accent);
    frame_rectangle(frame, 1, y + 1, width - 3, height - 2, theme->background);
    draw_row_icon(frame, view, y, width, row, theme->text);
    draw_field(frame, view, field, &own, name_text_box(view, y, width, row.depth), "", cursor_visible);
}

static uint32_t name_color(const Theme *theme, GitState state, uint32_t color) {
    switch (state) {
    case GIT_SAME:
        return color;
    case GIT_NEW:
        return theme->added;
    case GIT_CHANGED:
        return theme->changed;
    case GIT_CONFLICT:
        return theme->error;
    }

    return color;
}

void draw_file_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row) {
    float height = file_row_height(view);
    float room = columns_across(view, width);

    // Only the current file covers the line beside the list, so that it and its text are one surface.
    if (row.selected) {
        frame_rectangle(frame, 0, y, width - 1, height, theme->selection);
    } else if (row.current) {
        frame_rectangle(frame, 0, y, width, height, theme->background);
    } else if (row.under_mouse) {
        frame_rectangle(frame, 0, y, width - 1, height, (theme->border & 0xFFFFFF00) | 0x80);
    }

    uint32_t color = row.ignored                                      ? theme->muted
                     : row.selected || row.current || row.under_mouse ? theme->text
                                                                      : theme->file_name;
    float used = indent_of(view, width, row.depth) + NAME_COLUMN;
    draw_row_icon(frame, view, y, width, row, color);
    draw_words(frame, view, FILE_LIST_SIDE_PADDING + used * view->font.cell_width, y + 2, row.name,
               room > used ? (size_t)(room - used) : 0, name_color(theme, row.state, color));
}
