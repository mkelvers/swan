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
    size_t gap_line;       // Above it are so many rows that aren't part of the text.
    size_t gap_rows;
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
// How many rows are above a line.
size_t view_row(const View *view, size_t line);
// The line in a row, or the one below the gap if the row is in it. It can be after the last line.
size_t view_line_in(const View *view, size_t row);
size_t view_page(const View *view);
size_t view_offset_at(const View *view, const Editor *editor, float x, float y);
// Finds the character under a point. Returns false if there is none.
bool view_character_at(const View *view, const Editor *editor, float x, float y, size_t *offset);
Box view_character(const View *view, const Editor *editor, size_t offset);
// The column after the first so many bytes of what is composed, which begins at the column.
size_t view_composed(const Editor *editor, size_t length, size_t column);
Box view_cursor(const View *view, const Editor *editor);
