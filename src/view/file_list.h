#pragma once

#include "frame.h"
#include "layout.h"
#include "theme.h"

typedef struct {
    const char *name;
    size_t depth;
    bool folder;
    bool open;
    bool current;
    bool under_mouse;
    bool selected;
    bool ignored;
} FileRow;
// The space above the first row and below the last one.
#define FILE_LIST_PADDING 4.0f
// The space beside the rows, on each side.
#define FILE_LIST_SIDE 12.0f
float file_row_height(const View *view);
void draw_file_list(Frame *frame, const Theme *theme, float width, float height);
void draw_file_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row);
