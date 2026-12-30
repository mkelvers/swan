#pragma once

#include "editor/find.h"
#include "frame.h"
#include "layout.h"
#include "note.h"
#include "theme.h"

// `limit` becomes how many rows the popup can be scrolled.
Box popup_box(const View *view, Box anchor, const Note *note, size_t *limit);
// Returns the nearest place in the text if the point is outside.
size_t popup_offset_at(const View *view, Box anchor, const Note *note, size_t top, float x, float y);
void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const Note *note, size_t top,
                Match selected);
