#pragma once

#include "endings.h"

#include <stdbool.h>
#include <stddef.h>

// The file as the last commit has it, which the caller frees, and what Git does with the line endings on the disk.
// Returns false if it isn't in there, or if Git converts more than those. It waits for Git, so call it in the
// background.
bool committed_text(const char *path, char **text, size_t *length, Endings *endings);
