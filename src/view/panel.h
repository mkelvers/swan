#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

#define PANEL_ROW_LIMIT 10
typedef struct {
    const char *const *names;
    size_t count;
    size_t selected;
    const char *hint; // What the field says while it is empty.
} PanelRows;
size_t panel_row_limit(const View *view);
// The row can be beyond the last one.
size_t panel_row_at(const View *view, float y);
Box panel_box(const View *view, size_t rows);
Box panel_text_box(const View *view);
void draw_panel(Frame *frame, const View *view, const Editor *field, const Theme *theme, PanelRows rows,
                bool cursor_visible);
