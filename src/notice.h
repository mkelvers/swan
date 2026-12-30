#pragma once

#include "view/frame.h"
#include "view/theme.h"

typedef enum {
    PROGRESS_INSTALLING,
    PROGRESS_FILES,
    PROGRESS_KINDS,
} Progress;
// From 0 to 1. Shows nothing at 0.
void show_progress(Progress what, float done);
// `name` is what failed, for hide_failures.
void show_failure(const char *name, const char *problem);
void hide_failures(const char *name);
bool over_notice(float x, float y);
void move_over_notice(float x, float y);
void leave_notice(void);
void click_notice(void);
void draw_notice(Frame *frame, const Theme *theme);
void stop_notice(void);
