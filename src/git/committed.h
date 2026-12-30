#pragma once

#include <stdbool.h>
#include <stddef.h>

// The file as the last commit has it, which the caller frees. Returns false if it isn't in there, or if Git
// converts it. It waits for Git, so call it in the background.
bool committed_text(const char *path, char **text, size_t *length);
