#pragma once

#include "buffer.h"

#include <stdint.h>

#define CLUSTER_LIMIT 128
// Writes up to CLUSTER_LIMIT bytes and returns how many.
size_t walk_cluster(const Buffer *buffer, size_t offset, char *out);
size_t walk_next(const Buffer *buffer, size_t offset);
size_t walk_previous(const Buffer *buffer, size_t offset);
void walk_word(const Buffer *buffer, size_t offset, size_t *start, size_t *end);
bool walk_is_word(const Buffer *buffer, size_t offset);
size_t walk_word_start(const Buffer *buffer, size_t offset);
size_t walk_word_left(const Buffer *buffer, size_t offset);
size_t walk_word_right(const Buffer *buffer, size_t offset);
Place walk_to_offset(const Buffer *buffer, size_t line, size_t offset, int tab_width);
Place walk_to_column(const Buffer *buffer, size_t line, size_t column, int tab_width);
size_t walk_columns(const char *cluster, size_t length, size_t column, int tab_width);
