#pragma once

#include <stddef.h>

// Lines that differ between two texts. Without any new ones, the old ones were in front of the line where it starts.
typedef struct {
    size_t start;
    size_t count;
    size_t old_start;
    size_t old_count;
} LineChange;
// All of them in order, which the caller frees. How a line ends doesn't count, nor does a break after the last one.
LineChange *lines_compare(const char *old, size_t old_length, const char *text, size_t length, size_t *count);
// Where a line of the old text is in the new one. One that is gone leads to what is there now.
size_t lines_follow(const LineChange *changes, size_t count, size_t line);
