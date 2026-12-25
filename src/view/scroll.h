#pragma once

#include "layout.h"

// Moves by a distance in points, staying inside the document.
void scroll_by(View *view, const Editor *editor, double x, double y);

typedef enum {
    REVEAL_NEAREST, // Scroll as little as possible.
    REVEAL_CENTER,  // Put it mid-screen if it was out of sight.
} Reveal;

void scroll_to_cursor(View *view, const Editor *editor, Reveal reveal);

// The scrollbar's handle. Its height is zero when everything fits.
Box scroll_handle(const View *view, const Editor *editor);

// Scrolls so that the handle's top is at `y`.
void scroll_drag(View *view, const Editor *editor, float y);

#define SCROLLBAR_WIDTH 12.0f
