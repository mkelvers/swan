#pragma once

#include "commands.h"

size_t cursor_target(const Editor *editor, const Selection *selection, Command command, size_t page, size_t *goal);
size_t cursor_line_text(const Buffer *buffer, size_t line);
