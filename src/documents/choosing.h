#pragma once

#include "view/frame.h"
#include "view/theme.h"

// The bar with a tab for every open file. It isn't there while no file is open.
float tab_bar_space(void);
bool over_tab_bar(float x, float y);
// Goes to the tab that is there, or closes it if its × is there. Returns whether the current tab can be dragged from there.
bool click_tab_bar(float x);
void drag_tab(float x, float y);
// Scrolls while the tab is held at an edge of the bar. Returns false if it isn't, or if there is nothing more to see.
bool scroll_dragged_tab(void);
// Keeps the new order, or puts the tab back. Returns false if it had not moved.
bool drop_tab(bool keep);
void scroll_tab_bar(float x);
void move_over_tabs(float x, float y);
void leave_tabs(void);
void draw_tabs(Frame *frame, const Theme *theme);
void stop_choosing(void);
