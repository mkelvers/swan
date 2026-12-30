#pragma once

#include "frame.h"
#include "layout.h"

bool is_blank(const char *cluster, size_t size);
// Counts no further than the limit.
size_t count_columns(const char *text, size_t limit);
// Ends with an ellipsis if there are more columns than the limit. Returns how many columns it filled.
size_t draw_words(Frame *frame, const View *view, float x, float y, const char *text, size_t limit, uint32_t color);
