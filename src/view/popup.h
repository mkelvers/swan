#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

// Shows text right below the anchor, or above it if there is more room.
void draw_popup(Frame *frame, const View *view, const Theme *theme, Box anchor, const char *text);
