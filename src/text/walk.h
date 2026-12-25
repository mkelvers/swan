#pragma once

#include "buffer.h"

#include <stdint.h>

// Moving through a buffer by what people see: characters, words and columns.

// Longer clusters are cut here. Real ones are far shorter; only text made to
// cause trouble gets close.
#define CLUSTER_LIMIT 128

// Copies the cluster at `offset` into `out`, which holds CLUSTER_LIMIT bytes, and
// returns its size, or 0 at the end of the buffer.
size_t walk_cluster(const Buffer *buffer, size_t offset, char *out);

size_t walk_next(const Buffer *buffer, size_t offset);
size_t walk_previous(const Buffer *buffer, size_t offset);

// The word, run of punctuation or run of spaces around `offset`.
void walk_word(const Buffer *buffer, size_t offset, size_t *start, size_t *end);

// Whether the byte at `offset` belongs to a word.
bool walk_is_word(const Buffer *buffer, size_t offset);

size_t walk_word_left(const Buffer *buffer, size_t offset);
size_t walk_word_right(const Buffer *buffer, size_t offset);

// These two remember where they have been, so call them on the main thread only.

// The place in `line` at or before `offset`.
Place walk_to_offset(const Buffer *buffer, size_t line, size_t offset, int tab_width);

// The place in `line` whose character covers `column`, or the end of the line.
Place walk_to_column(const Buffer *buffer, size_t line, size_t column, int tab_width);

// The columns taken by a cluster that begins at `column`.
size_t walk_columns(const char *cluster, size_t length, size_t column, int tab_width);
