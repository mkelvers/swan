#pragma once

#include "editor/find.h"
#include "frame.h"
#include "layout.h"
#include "server/server.h"
#include "theme.h"

typedef struct {
    Syntax *syntax;
    const char *query;
    size_t query_length;
    bool cursor_visible;
    const Problem *problems;
    size_t problem_count;
    bool message_visible;
    const Match *marks;
    size_t mark_count;
} DrawOptions;
void draw_editor(Frame *frame, View *view, const Editor *editor, const Theme *theme, DrawOptions options);
typedef struct {
    bool focused;
    bool cursor_visible;
    bool missing;
} FindBarState;
// For a field with one line of text. The box is where its text goes.
size_t field_offset(const View *view, const Editor *field, Box text, float x);
Box field_cursor(const View *view, const Editor *field, Box text);
#define PANEL_ROW_LIMIT 10
typedef struct {
    const char *const *names;
    size_t count;
    size_t selected;
} PanelRows;
// How many rows the window has room for below the text.
size_t panel_row_limit(const View *view);
// Counts from the first row, also beyond the last one.
size_t panel_row_at(const View *view, float y);
Box panel_box(const View *view, size_t rows);
Box panel_text_box(const View *view);
void draw_panel(Frame *frame, const View *view, const Editor *field, const Theme *theme, PanelRows rows,
                bool cursor_visible);
Box find_bar_box(const View *view);
Box find_text_box(const View *view);
void draw_find_bar(Frame *frame, const View *view, const Editor *field, const Theme *theme, FindBarState state);
float source_header_height(const View *view);
// What a file that is only read shows above its text.
void draw_source_header(Frame *frame, const View *view, const Theme *theme, const char *path,
                        const char *label, bool focused);
