#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    ENDINGS_KEPT,
    ENDINGS_GUESSED,   // They are converted if the file looks like text.
    ENDINGS_CONVERTED, // Each "\r\n" is "\n" to Git.
} Endings;
// `text` is what Git has of the file now. Git doesn't guess for one that already has "\r\n" there.
Endings settle_endings(Endings endings, const char *text, size_t length);
// `text` is the one on the disk.
bool converts_endings(Endings endings, const char *text, size_t length);
// Changes the text itself, and returns its new length.
size_t unify_endings(char *text, size_t length);
