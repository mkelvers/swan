#pragma once

#include <stdbool.h>
#include <stddef.h>

// Whether Git has another text of each file than what is on disk, in more than the line endings. Git LFS, for example,
// only gives it a pointer to the file. Each path is relative to the folder and ends with a zero. The caller frees the
// answers. It only reads settings and runs none of the programs in them, but waits for Git, so call it in the
// background.
bool *find_conversions(const char *folder, const char *paths, size_t length, size_t count);
