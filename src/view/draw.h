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
// For a text that is put together from several files.
typedef struct {
    Syntax *syntax; // NULL if its file has none.
    size_t start;   // In its file.
    size_t number;  // 0 if none is shown.
    size_t muted;   // So many bytes at its start are muted.
    bool strong;
    bool name; // The line is the name of a file.
    LineState state; // For the color of a file name, or what is behind another line.
} ListedLine;
// Its old lines are in the gap of the view.
typedef struct {
    LineChange change;
    const Buffer *text; // The old text.
    Syntax *syntax;     // Of the old text.
    bool pointed;       // The mouse is over the restore button.
} OpenChange;
typedef struct {
    Syntax *syntax;
    const ListedLine *lines; // One for each line, used instead of `syntax`. NULL for a file.
    const char *query;
    size_t query_length;
    bool cursor_visible;
    const Problem *problems;
    size_t problem_count;
    bool message_visible;
    const Use *uses;
    size_t use_count;
    const Match *link; // NULL if there is none.
    const LineChange *changes; // Sorted by line.
    size_t change_count;
    const OpenChange *open_change; // NULL if there is none.
    bool more; // There is more than the text has.
} DrawOptions;
// Stays in sight for as long as the change does.
Box restore_button(const View *view, const LineChange *change);
void draw_editor(Frame *frame, View *view, const Editor *editor, const Theme *theme, DrawOptions options);
typedef struct {
    bool focused;
    bool cursor_visible;
    bool missing;
} FindBarState;
// These are for a field with one line. The box is where its text goes.
size_t field_offset(const View *view, const Editor *field, Box text, float x);
Box field_cursor(const View *view, const Editor *field, Box text);
void draw_field(Frame *frame, const View *view, const Editor *field, const Theme *theme, Box text, const char *hint,
                bool cursor_visible);
Box find_bar_box(const View *view);
Box find_text_box(const View *view);
void draw_find_bar(Frame *frame, const View *view, const Editor *field, const Theme *theme, FindBarState state);
