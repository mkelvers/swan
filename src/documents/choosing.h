#pragma once

#include "view/frame.h"
#include "view/theme.h"

// 0 while no file is open.
float tab_bar_space(void);
bool over_tab_bar(float x, float y);
// Goes to the tab that is there, or closes it if its × is there. Returns whether a drag can begin there.
bool click_tab_bar(float x);
void drag_tab(float x, float y);
// Call it again for as long as it returns true, which means that there is more to scroll.
bool scroll_dragged_tab(void);
// Puts the tab back unless `keep` is set. Returns false if it hadn't moved.
bool drop_tab(bool keep);
void scroll_tab_bar(float x);
void move_over_tabs(float x, float y);
void leave_tabs(void);
void draw_tabs(Frame *frame, const Theme *theme);
void stop_choosing(void);
