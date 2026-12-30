#pragma once

#include "view/frame.h"
#include "view/theme.h"

void press_file(const char *path, float x, float y);
void drag_files(float x, float y);
bool keep_dragging_files(void);
// Moves the files, or clicks the one that was pressed if the mouse didn't move.
void release_files(void);
bool cancel_files(void);
// NULL if the files can't be dropped there.
const char *drop_folder(void);
void draw_dragged_files(Frame *frame, const Theme *theme);
