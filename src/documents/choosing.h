#pragma once

#include "view/frame.h"
#include "view/theme.h"

// 0 while no tab is open.
float tab_bar_space(void);
bool over_tab_bar(float x, float y);
// Returns whether a drag can begin there, and not whether it did something.
bool click_tab_bar(float x);
void drag_tab(float x, float y);
// Call it again for as long as it returns true, which means that there is more to scroll.
bool scroll_dragged_tab(void);
bool drop_tab(bool keep);
void scroll_tab_bar(float x);
void move_over_tabs(float x, float y);
void leave_tabs(void);
void draw_tabs(Frame *frame, const Theme *theme);
void stop_choosing(void);
