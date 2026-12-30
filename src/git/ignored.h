#pragma once

#include "git.h"

// What Git ignores in some folders. The paths are whole and without links.
typedef struct {
    char **paths;
    size_t count;
} IgnoredPaths;
// Asks the repository that the folder is in, which knows nothing about other repositories inside it. Nothing counts as
// ignored without Git, or if the folder itself is ignored. It waits for Git, so call it in the background.
void ignored_add(IgnoredPaths *ignored, const char *folder);
// Also true for what is in an ignored folder.
bool ignored_holds(const IgnoredPaths *ignored, const char *path);
void ignored_free(IgnoredPaths *ignored);
