#pragma once

#include "view/frame.h"
#include "view/theme.h"

// The bar with a tab for every open file. It isn't there while no file is open.
float tab_bar_space(void);
bool over_tab_bar(float x, float y);
// Goes to the tab that is there, or closes it if its × is there.
void click_tab_bar(float x);
void scroll_tab_bar(float x);
void move_over_tabs(float x, float y);
void leave_tabs(void);
void draw_tabs(Frame *frame, const Theme *theme);
void stop_choosing(void);
