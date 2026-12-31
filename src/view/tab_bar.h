#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

typedef struct {
    bool current;
    bool under_mouse;
    bool close_under_mouse;
    bool dragged;
} TabState;
float tab_bar_height(const View *view);
float tab_width(const View *view, const char *name);
// `width` is that of the tab, and `x` begins at its left edge.
bool on_tab_close(const View *view, float width, float x);
void draw_tab_bar(Frame *frame, const View *view, const Theme *theme, float width);
void draw_tab(Frame *frame, const View *view, const Theme *theme, float x, const char *name, TabState state);
