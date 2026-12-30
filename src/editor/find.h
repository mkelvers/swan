#pragma once

#include "editor/text/buffer.h"

typedef struct {
    size_t start;
    size_t end;
} Match;
bool find_first(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
// Finds the next match, with all that overlap it. So what is found doesn't depend on where the search begins.
bool find_covered(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
bool find_last(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
