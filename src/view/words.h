#pragma once

#include "frame.h"
#include "layout.h"

bool is_blank(const char *cluster, size_t size);
// In both, the limit counts columns, and the text ends with a zero byte.
size_t count_columns(const char *text, size_t limit);
size_t draw_words(Frame *frame, const View *view, float x, float y, const char *text, size_t limit, uint32_t color);
