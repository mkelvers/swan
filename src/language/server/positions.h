#pragma once

#include "editor/text/buffer.h"

#include <stdint.h>

// Counts UTF-16 units, the only way that every language server understands.
typedef struct {
    size_t line;
    size_t unit;
} Position;
Position position_at(const Buffer *text, size_t offset);
// Moves a position outside the text to the nearest one inside.
size_t position_offset(const Buffer *text, Position position);
// Bytes that aren't UTF-8 become U+FFFD, which counts as one unit, just as position_at counts them.
// A carriage return without a line feed becomes a space, so positions still fit.
char *position_text(const Buffer *text, size_t start, size_t end, size_t *length);
