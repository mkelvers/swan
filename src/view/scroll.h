#pragma once

#include "layout.h"

void scroll_by(View *view, const Editor *editor, double x, double y);
typedef enum {
    REVEAL_NEAREST,
    REVEAL_CENTER,
} Reveal;
void scroll_to_cursor(View *view, const Editor *editor, Reveal reveal);
Box scroll_handle(const View *view, const Editor *editor);
// Returns where the handle is when the line is at the top of the window.
double scroll_map(const View *view, const Editor *editor, size_t line);
void scroll_drag(View *view, const Editor *editor, float y);
#define SCROLLBAR_WIDTH 12.0f
