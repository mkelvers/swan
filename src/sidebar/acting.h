#pragma once

#include <stdbool.h>

typedef enum {
    ACT_NEW_FILE,
    ACT_NEW_FOLDER,
    ACT_CUT,
    ACT_COPY,
    ACT_PASTE,
    ACT_DUPLICATE,
    ACT_RENAME,
    ACT_DELETE,
    ACT_UNDO,
    ACT_REDO,
} Act;
bool can_act(Act what);
// Does nothing if it can't.
void act(Act what);
