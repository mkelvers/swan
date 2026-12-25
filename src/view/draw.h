#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

typedef struct {
    const char *query;
    size_t query_length;
    bool cursor_visible;
} DrawOptions;

// Draws the text, line numbers, selection and scrollbar.
void draw_editor(Frame *frame, View *view, const Editor *editor, const Theme *theme, DrawOptions options);

typedef struct {
    bool focused;
    bool cursor_visible;
    bool missing; // Nothing matches the query.
} FindBarState;

Box find_bar_box(const View *view);

// Lays out the find field inside its bar. The result works with view_offset_at
// and friends once positions are made relative to the bar's box.
View find_bar_view(const View *view, const Editor *field);

void draw_find_bar(Frame *frame, const View *view, const Editor *field, const Theme *theme, FindBarState state);
