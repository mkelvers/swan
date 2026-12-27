#pragma once

#include <stdbool.h>

// What happened to a file since the last commit. Of several, the last one counts for the folder that they are in.
typedef enum {
    GIT_SAME,
    GIT_NEW,
    GIT_CHANGED,
    GIT_CONFLICT,
} GitState;
typedef struct GitChanges GitChanges;
// Everything in the folder that differs from the last commit. It waits for Git, so call it in the background. NULL if
// Git can't tell.
GitChanges *changes_find(const char *folder);
void changes_free(GitChanges *changes);
// The path begins in the folder that was asked about. A folder has the state of what is in it.
GitState changes_state(const GitChanges *changes, const char *path);
