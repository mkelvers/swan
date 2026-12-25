#pragma once

#include "draw.h"

// Right below the anchor, or above it if there is more room. The width follows the lines around the one given.
Box preview_box(const View *window, Box anchor, const Editor *editor, size_t line);
// The first line to show, so that one that belongs to those above it, such as the name at the end of a struct in C,
// isn't alone.
size_t preview_first_line(const View *view, const Buffer *text, size_t line);
void draw_preview(Frame *frame, Box box, View *view, const Editor *editor, const Theme *theme, const char *path,
                  DrawOptions options);
