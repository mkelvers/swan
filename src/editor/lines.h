#pragma once

#include "editor.h"

typedef struct {
    size_t first;
    size_t last;
} Lines;
Lines selected_lines(const Editor *editor, const Selection *selection);
// Includes the line break.
size_t line_limit(const Buffer *buffer, size_t line);
// The caller frees it.
char *match_newlines(const Editor *editor, const char *text, size_t length, size_t *matched_length);
void delete_lines(Editor *editor);
void move_lines(Editor *editor, bool down);
void copy_lines(Editor *editor, bool down);
void newline(Editor *editor);
void open_line(Editor *editor, bool below);
void select_line(Editor *editor);
void indent(Editor *editor);
void outdent(Editor *editor);
