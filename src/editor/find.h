#pragma once

#include "editor/text/buffer.h"

typedef struct {
    size_t start;
    size_t end;
} Match;
// Leaves `match` as it is if it finds nothing.
bool find_first(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
// Matches that overlap count as one, so that it doesn't matter where the search begins.
bool find_covered(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
bool find_last(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
