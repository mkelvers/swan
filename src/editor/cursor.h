#pragma once

#include "commands.h"

// Where `command` takes the cursor. Sets `goal` to the column to keep aiming for.
size_t cursor_target(const Editor *editor, const Selection *selection, Command command, size_t page, size_t *goal);

// Where the text of a line begins, after its indentation.
size_t cursor_line_text(const Buffer *buffer, size_t line);
