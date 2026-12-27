#pragma once

#include "editor/text/buffer.h"
#include "git/lines.h"

#include <stdint.h>

typedef struct {
    const LineChange *list;
    size_t count;
    const Buffer *old; // The text from the last commit. NULL if there is none, or if it isn't known yet.
    uint64_t version;  // Another one for each list.
} Marks;
// The lines of the current tab that differ from the last commit. They are found in the background after the text has
// changed or another tab has come, which redraws the window. Until then it returns the ones from before.
Marks visible_marks(void);
// The same for the text as it is right now. The caller frees the list.
LineChange *find_marks_now(size_t *count);
// Reads the last commit again. Call it when there may be another one.
void refresh_marks(void);
void stop_marking(void);
