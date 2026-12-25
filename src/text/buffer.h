#pragma once

#include "places.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct Buffer Buffer;
Buffer *buffer_new(char *bytes, size_t length);
Buffer *buffer_copy(const Buffer *buffer);
void buffer_free(Buffer *buffer);
void buffer_restore(Buffer *buffer, const Buffer *source);
void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length);
size_t buffer_length(const Buffer *buffer);
size_t buffer_read(const Buffer *buffer, size_t offset, size_t length, char *out);
const char *buffer_chunk(const Buffer *buffer, size_t offset, size_t *length);
size_t buffer_line_count(const Buffer *buffer);
size_t buffer_line_at(const Buffer *buffer, size_t offset);
size_t buffer_line_start(const Buffer *buffer, size_t line);
size_t buffer_line_end(const Buffer *buffer, size_t line);

// Remembers a place along a long line, so that finding a column needn't begin at its
// start, and returns the offset from which another is worth remembering. Edits forget
// the places they could change, and copies keep their own. These two are the exception
// to reading from any thread: main thread only.
size_t buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place);

// The furthest remembered place within both limits, or the start of the line.
Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
