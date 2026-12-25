#pragma once

#include <stdbool.h>
#include <stddef.h>

// The text of a document, stored as raw bytes. Offsets are byte offsets.
//
// A buffer may be read from any thread, but it must be edited, copied and freed
// on the main thread. To read text in the background, take a copy first.
typedef struct Buffer Buffer;

// Takes ownership of `bytes`, which must come from malloc. NULL means empty.
Buffer *buffer_new(char *bytes, size_t length);

// Shares all text with the original, so it costs the same for any size.
Buffer *buffer_copy(const Buffer *buffer);

void buffer_free(Buffer *buffer);

// Makes `buffer` hold what `source` holds. Both must share the same origin.
void buffer_restore(Buffer *buffer, const Buffer *source);

// Replaces [start, end) with `text`, which must not point into this buffer.
void buffer_replace(Buffer *buffer, size_t start, size_t end, const char *text, size_t length);

size_t buffer_length(const Buffer *buffer);

// Copies up to `length` bytes and returns how many there were.
size_t buffer_read(const Buffer *buffer, size_t offset, size_t length, char *out);

// Returns the stored run of bytes that begins at `offset`, or NULL at the end.
// It stays valid until the buffer is edited or freed.
const char *buffer_chunk(const Buffer *buffer, size_t offset, size_t *length);

size_t buffer_line_count(const Buffer *buffer);

// The line that contains `offset`. Lines count from zero.
size_t buffer_line_at(const Buffer *buffer, size_t offset);

size_t buffer_line_start(const Buffer *buffer, size_t line);

// The end of the line's text, before its "\n" or "\r\n".
size_t buffer_line_end(const Buffer *buffer, size_t line);

// The start of a character and the column it is shown at.
typedef struct {
    size_t offset;
    size_t column;
} Place;

// Remembers places along one long line, so that finding a column needn't begin at
// its start. Edits forget the places they could change, and copies keep their own.
// These two are the exception to reading from any thread: main thread only.
void buffer_remember(const Buffer *buffer, size_t line_start, int tab_width, Place place);

// The furthest remembered place within both limits, or the start of the line.
Place buffer_recall(const Buffer *buffer, size_t line_start, int tab_width, size_t offset_limit, size_t column_limit);
