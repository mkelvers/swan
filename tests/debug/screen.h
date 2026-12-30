#pragma once

#include "events.h"

void draw_now(void);
void show_window_for_debugging(float width, float height);
// Returns false if there is no such question.
bool answer_from_screen(Json *json, const char *what);
bool write_picture(const char *path);
// The middle of the first character of these words, where the topmost ones count. Returns false if they aren't on the
// screen.
bool text_place(const char *words, float *x, float *y);
