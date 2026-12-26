#pragma once

#include "editor/find.h"
#include "frame.h"
#include "layout.h"
#include "note.h"
#include "theme.h"

// A line below the anchor, or above it if there is more room. The limit is how many rows it can be scrolled.
Box popup_box(const View *view, Box anchor, const Note *note, size_t *limit);
// The nearest place in the text to a point, also to one outside of the popup.
size_t popup_offset_at(const View *view, Box anchor, const Note *note, size_t top, float x, float y);
void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const Note *note, size_t top,
                Match selected);
