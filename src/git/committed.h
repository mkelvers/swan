#pragma once

#include "endings.h"

#include <stdbool.h>
#include <stddef.h>

// Waits for Git, so call it in the background. The caller frees the text. `endings` is about the text on the disk, not
// about this one. Returns false if the last commit doesn't have the file, or if Git converts more than its line
// endings.
bool committed_text(const char *path, char **text, size_t *length, Endings *endings);
