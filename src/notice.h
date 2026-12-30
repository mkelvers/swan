#pragma once

#include "view/frame.h"
#include "view/theme.h"

// From 0 to 1. Shows nothing at 0.
void show_progress(float done);
// Shows a mark in the corner until it is clicked. `name` is what failed, for hide_failures.
void show_failure(const char *name, const char *problem);
// Call it when what has this name works again.
void hide_failures(const char *name);
bool over_notice(float x, float y);
void move_over_notice(float x, float y);
void leave_notice(void);
void click_notice(void);
void draw_notice(Frame *frame, const Theme *theme);
void stop_notice(void);
