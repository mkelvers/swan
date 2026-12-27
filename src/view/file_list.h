#pragma once

#include "editor/editor.h"
#include "frame.h"
#include "git/changes.h"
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
    GitState state;
} FileRow;
// The space above the first row and below the last one.
#define FILE_LIST_PADDING 4.0f
// The space beside the rows, on each side.
#define FILE_LIST_SIDE 12.0f
float file_row_height(const View *view);
void draw_file_list(Frame *frame, const Theme *theme, float width, float height);
// Where the text goes in a field that has the place of a name.
Box name_text_box(const View *view, float y, float width, size_t depth);
// The icon is that of the name in the field, which is red if the name can't be used.
void draw_name_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row,
                   const Editor *field, bool wrong, bool cursor_visible);
void draw_file_row(Frame *frame, const View *view, const Theme *theme, float y, float width, FileRow row);
