#pragma once

#include "editor/editor.h"
#include "platform/platform.h"

typedef struct {
    float width;
    float height;
    float scale;
    FontSize font;
    double scroll_x;
    double scroll_y;
    size_t widest;
    size_t highest_number; // Beside a line, or 0 if the lines are numbered from 1.
} View;
typedef struct {
    float x;
    float y;
    float width;
    float height;
} Box;
#define VIEW_TOP 8.0f
float view_snap(const View *view, double value);
float view_text_left(const View *view, const Editor *editor);
float view_line_top(const View *view, size_t line);
size_t view_page(const View *view);
size_t view_offset_at(const View *view, const Editor *editor, float x, float y);
// Finds the character under a point. Returns false if there is none.
bool view_character_at(const View *view, const Editor *editor, float x, float y, size_t *offset);
Box view_character(const View *view, const Editor *editor, size_t offset);
Box view_cursor(const View *view, const Editor *editor);
