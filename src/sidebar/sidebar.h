#pragma once

#include "view/frame.h"
#include "view/theme.h"

// The files of the workspace. It isn't there without one.
float sidebar_space(void);
// Shows the files of the workspace that is open now, or nothing without one.
void restart_sidebar(void);
// Reads them again.
void refresh_sidebar(void);
bool over_sidebar(float x, float y);
void click_sidebar(float x, float y);
void scroll_sidebar(float y);
void move_over_sidebar(float x, float y);
void leave_sidebar(void);
// The line that ends it, which can be dragged. It is a little wider than it looks.
bool over_sidebar_edge(float x, float y);
void drag_sidebar_edge(float x);
void draw_sidebar(Frame *frame, const Theme *theme);
void stop_sidebar(void);
