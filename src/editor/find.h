#pragma once

#include "editor/text/buffer.h"

typedef struct {
    size_t start;
    size_t end;
} Match;
bool find_first(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
bool find_last(const Buffer *buffer, const char *query, size_t length, size_t from, size_t limit, Match *match);
