#pragma once

#include "editor/find.h"
#include "frame.h"
#include "git/lines.h"
#include "language/server/server.h"
#include "layout.h"
#include "theme.h"

typedef enum {
    LINE_SAME,
    LINE_ADDED,
    LINE_CHANGED,
    LINE_REMOVED,
} LineState;
// A line of a text that is put together from several files.
typedef struct {
    Syntax *syntax; // Of its file. NULL if it has none.
    size_t start;   // In its file.
    size_t number;  // 0 if none is shown.
    size_t muted;   // The first so many bytes.
    bool strong;
    bool name; // Of a file.
    LineState state; // Colors the name, or what is behind another line.
} ListedLine;
// A change with its old lines above the new ones. They are in the gap of the view.
typedef struct {
    LineChange change;
    const Buffer *text; // The old one.
    Syntax *syntax;     // Of the old text.
    bool pointed;       // The mouse is over its button.
} OpenChange;
typedef struct {
    Syntax *syntax;
    const ListedLine *lines; // One for each line, instead of the syntax. NULL for a file.
    const char *query;
    size_t query_length;
    bool cursor_visible;
    const Problem *problems;
    size_t problem_count;
    bool message_visible;
    const Use *uses;
    size_t use_count;
    const Match *link; // NULL if there is none.
    const LineChange *changes; // In order.
    size_t change_count;
    const OpenChange *open_change; // NULL if there is none.
    bool more; // Than the text has.
} DrawOptions;
// The button that puts the old lines back. It stays in sight for as long as the change does.
Box restore_button(const View *view, const LineChange *change);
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
