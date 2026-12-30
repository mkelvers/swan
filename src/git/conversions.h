#pragma once

#include "endings.h"
#include "git.h"

typedef struct {
    // Git converts more than the line endings, or didn't answer. Git LFS, for example, only gives it a pointer to the
    // file.
    bool opaque;
    Endings endings;
} Conversion;
// Each path is relative to the folder of the place and ends with a zero. The caller frees the answers. It only reads
// settings and runs none of the programs in them, but waits for Git, so call it in the background.
Conversion *find_conversions(const GitPlace *place, const char *paths, size_t length, size_t count);
