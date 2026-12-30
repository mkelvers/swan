#pragma once

#include <stddef.h>

// If `count` is 0, the old lines were in front of the line `start`.
typedef struct {
    size_t start;
    size_t count;
    size_t old_start;
    size_t old_count;
} LineChange;
// The caller frees them. They are in order. A line that only ends differently differs too.
LineChange *lines_compare(const char *old, size_t old_length, const char *text, size_t length, size_t *count);
// An old line that is gone leads to what is there now.
size_t lines_follow(const LineChange *changes, size_t count, size_t line);
