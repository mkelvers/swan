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
// Takes the bytes, which may be NULL if there are none.
Buffer *buffer_new(char *bytes, size_t length);
// The copy remembers only a few places in long lines, because the history has a copy for every step. Copies share their
// text and count its owners without a lock, so only one thread may copy, change or free them. Another one may meanwhile
// read a copy of its own with buffer_read or buffer_chunk, but not look for columns in it, because copies share the
// places that they remember.
Buffer *buffer_copy(const Buffer *buffer);
void buffer_free(Buffer *buffer);
// The source needn't be a copy, and stays as it is.
void buffer_restore(Buffer *buffer, const Buffer *source);
void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length);
// Grows with every edit and comes back with the text that is restored, so of two copies it tells which one is older.
uint64_t buffer_version(const Buffer *buffer);
bool buffer_difference(const Buffer *before, const Buffer *after, Change *change);
size_t buffer_length(const Buffer *buffer);
size_t buffer_read(const Buffer *buffer, size_t offset, size_t length, char *out);
// Returns the text from the offset to the end of its piece, or NULL at the end of the whole text.
const char *buffer_chunk(const Buffer *buffer, size_t offset, size_t *length);
// Returns the text that ends at the offset, or NULL at the start.
const char *buffer_chunk_before(const Buffer *buffer, size_t offset, size_t *length);
size_t buffer_line_count(const Buffer *buffer);
size_t buffer_line_at(const Buffer *buffer, size_t offset);
size_t buffer_line_start(const Buffer *buffer, size_t line);
size_t buffer_line_end(const Buffer *buffer, size_t line);
size_t buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place);
Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
