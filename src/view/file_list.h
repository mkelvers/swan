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
    bool ignored;
} FileRow;
// The space above the first row and below the last one.
#define FILE_LIST_PADDING 4.0f
// The space beside the rows, on each side.
#define FILE_LIST_SIDE 12.0f
float file_row_height(const View *view);
void draw_file_list(Frame *frame, const Theme *theme, float width, float height);
void draw_file_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row);
// Shows how far the list is scrolled. Each is a part of the whole list, from 0 to 1.
void draw_file_scroll(Frame *frame, const View *view, const Theme *theme, Box list, float above, float visible);
