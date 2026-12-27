#pragma once

#include "view/frame.h"
#include "view/theme.h"

// How much of the work is done, from 0 to 1. It isn't shown at 0.
void show_progress(float done);
// A mark in the corner that has the whole message when the mouse is on it. It stays until it is clicked.
void show_failure(const char *name, const char *problem);
// Takes away what was said about something that works again.
void hide_failures(const char *name);
bool over_notice(float x, float y);
void move_over_notice(float x, float y);
void leave_notice(void);
void click_notice(void);
void draw_notice(Frame *frame, const Theme *theme);
void stop_notice(void);
