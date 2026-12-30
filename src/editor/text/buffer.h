#pragma once

#include "places.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Buffer Buffer;
typedef struct {
    size_t start;
    size_t old_end;
    size_t new_end;
} Change;
Buffer *buffer_new(char *bytes, size_t length);
// The copy remembers only a few places in long lines, because the history has one for every step.
Buffer *buffer_copy(const Buffer *buffer);
void buffer_free(Buffer *buffer);
// Takes the text of another one, which needn't be a copy, and what it remembers. Keeps the places that are still right.
void buffer_restore(Buffer *buffer, const Buffer *source);
void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length);
// Grows with every edit and comes back with the text that is restored, so of two copies it tells which text is older.
uint64_t buffer_version(const Buffer *buffer);
bool buffer_difference(const Buffer *before, const Buffer *after, Change *change);
size_t buffer_length(const Buffer *buffer);
size_t buffer_read(const Buffer *buffer, size_t offset, size_t length, char *out);
const char *buffer_chunk(const Buffer *buffer, size_t offset, size_t *length);
// The text that ends at the offset.
const char *buffer_chunk_before(const Buffer *buffer, size_t offset, size_t *length);
size_t buffer_line_count(const Buffer *buffer);
size_t buffer_line_at(const Buffer *buffer, size_t offset);
size_t buffer_line_start(const Buffer *buffer, size_t line);
size_t buffer_line_end(const Buffer *buffer, size_t line);
size_t buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place);
Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
