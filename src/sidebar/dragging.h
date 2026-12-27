#pragma once

#include "view/frame.h"
#include "view/theme.h"

// A press on a file becomes a drag of everything that is selected once the mouse has moved.
void press_file(const char *path, float x, float y);
void drag_files(float x, float y);
// Scrolls at an edge of the list, and opens a folder that the files are held over. Returns false if nothing is dragged.
bool keep_dragging_files(void);
// Moves the files, or clicks the one that was pressed if the mouse didn't move.
void release_files(void);
// Returns false if nothing was dragged.
bool cancel_files(void);
// The folder that the files would move to, or NULL.
const char *drop_folder(void);
void draw_dragged_files(Frame *frame, const Theme *theme);
