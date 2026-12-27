#pragma once

#include <stdbool.h>

// What can be done with the selected files.
typedef enum {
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
