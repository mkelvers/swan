#pragma once

#include "editor.h"

typedef struct {
    size_t first;
    size_t last;
} Lines;
Lines selected_lines(const Editor *editor, const Selection *selection);
// Where the line ends, with its line break.
size_t line_limit(const Buffer *buffer, size_t line);
// Text from elsewhere, with the line endings of the document. The caller frees it.
char *match_newlines(const Editor *editor, const char *text, size_t length, size_t *matched_length);
void delete_lines(Editor *editor);
void move_lines(Editor *editor, bool down);
void copy_lines(Editor *editor, bool down);
// Starts a new line at the cursor, as far in as the one before.
void newline(Editor *editor);
void open_line(Editor *editor, bool below);
void select_line(Editor *editor);
void indent(Editor *editor);
void outdent(Editor *editor);
