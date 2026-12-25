#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

// Right below the anchor, or above it if there is more room. The limit is how many rows it can be scrolled.
Box popup_box(const View *view, Box anchor, const char *text, size_t *limit);
void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const char *text, size_t top);
