#pragma once

#include "editor/find.h"
#include "frame.h"
#include "language/server/server.h"
#include "layout.h"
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
void draw_field(Frame *frame, const View *view, const Editor *field, const Theme *theme, Box text, const char *hint,
                bool cursor_visible);
Box find_bar_box(const View *view);
Box find_text_box(const View *view);
void draw_find_bar(Frame *frame, const View *view, const Editor *field, const Theme *theme, FindBarState state);
float source_header_height(const View *view);
// What a file that is only read shows above its text.
void draw_source_header(Frame *frame, const View *view, const Theme *theme, const char *path,
                        const char *label, bool focused);
