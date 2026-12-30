#pragma once

#include "events.h"

void draw_now(void);
void show_window_for_debugging(float width, float height);
// Returns false if there is no such question.
bool answer_from_screen(Json *json, const char *what);
bool write_picture(const char *path);
// The middle of the text on the screen that has these words. Returns false if there is none.
bool text_place(const char *words, float *x, float *y);
