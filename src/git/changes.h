#pragma once

#include "git.h"

// A folder has the last of the states that its files have, so the order matters.
typedef enum {
    GIT_SAME,
    GIT_NEW,
    GIT_CHANGED,
    GIT_CONFLICT,
} GitState;
typedef struct GitChanges GitChanges;
// Waits for Git, so call it in the background. NULL if Git can't tell.
GitChanges *changes_find(const GitPlace *place);
void changes_free(GitChanges *changes);
// The path is relative to the folder that was asked about.
GitState changes_state(const GitChanges *changes, const char *path);
