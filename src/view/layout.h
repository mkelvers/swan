#pragma once

#include "editor/editor.h"
#include "platform.h"

// Where everything is. Positions are in points; `scale` is pixels per point.
typedef struct {
    float width;
    float height;
    float scale;
    FontSize font;
    double scroll_x;
    double scroll_y;
    // The widest line drawn so far, which decides how far one can scroll sideways.
    size_t widest;
} View;

typedef struct {
    float x;
    float y;
    float width;
    float height;
} Box;

// Space above the first line.
#define VIEW_TOP 8.0f

// Rounds to a whole pixel so that text and lines stay sharp.
float view_snap(const View *view, double value);

// Where text begins, right of the line numbers.
float view_text_left(const View *view, const Editor *editor);

float view_line_top(const View *view, size_t line);

// How many whole lines fit on screen.
size_t view_page(const View *view);

// The offset nearest to a point.
size_t view_offset_at(const View *view, const Editor *editor, float x, float y);

// Where the cursor is drawn, including any text still being composed.
Box view_cursor(const View *view, const Editor *editor);
