#pragma once

#include "layout.h"

void scroll_by(View *view, const Editor *editor, double x, double y);
void scroll_into_limit(View *view, const Editor *editor);
// The height of the empty space below the text.
double scroll_blank(const View *view, const Editor *editor);
// Leaves at most so much of it.
void scroll_with_blank(View *view, const Editor *editor, double y, double blank);
typedef enum {
    REVEAL_NEAREST,
    REVEAL_CENTER,
} Reveal;
void scroll_to_cursor(View *view, const Editor *editor, Reveal reveal);
Box scroll_handle(const View *view, const Editor *editor);
double scroll_map(const View *view, const Editor *editor, size_t line);
void scroll_drag(View *view, const Editor *editor, float y);
#define SCROLLBAR_WIDTH 12.0f
