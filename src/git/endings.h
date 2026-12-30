#pragma once

#include <stdbool.h>
#include <stddef.h>

// What Git makes of the line endings of a file on the disk before it compares or commits it.
typedef enum {
    ENDINGS_KEPT,
    ENDINGS_GUESSED,   // They are converted if the file looks like text.
    ENDINGS_CONVERTED, // Each "\r\n" is "\n" to Git.
} Endings;
// Git doesn't guess for a file that it already has with "\r\n". The text is the one that it has now.
Endings settle_endings(Endings endings, const char *text, size_t length);
// Whether Git converts this text from the disk.
bool converts_endings(Endings endings, const char *text, size_t length);
// Makes each "\r\n" a "\n", and returns how long the text is then.
size_t unify_endings(char *text, size_t length);
