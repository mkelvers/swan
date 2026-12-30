#pragma once

#include "endings.h"
#include "git.h"

// How the text that Git has of a file differs from the one on the disk.
typedef struct {
    bool opaque; // In more than the line endings. Git LFS, for example, only gives it a pointer to the file.
    Endings endings;
} Conversion;
// Each path is relative to the folder of the place and ends with a zero. The caller frees the answers. It only reads
// settings and runs none of the programs in them, but waits for Git, so call it in the background.
Conversion *find_conversions(const GitPlace *place, const char *paths, size_t length, size_t count);
