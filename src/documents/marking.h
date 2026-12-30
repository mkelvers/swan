#pragma once

#include "editor/text/buffer.h"
#include "git/endings.h"
#include "git/lines.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const LineChange *list;
    size_t count;
    const Buffer *old; // The text from the last commit. NULL if there is none, or if it isn't known yet.
    Endings endings;   // What Git does with those of the text that is there now.
    uint64_t version;  // Another one for each list.
    bool ready;        // False until the first list for the file is there.
} Marks;
// The lines of the current tab that differ from the last commit. They are found in the background after the text has
// changed or another tab has come, which redraws the window. Until then it returns the ones from before.
Marks visible_marks(void);
// What differs from an old text right now, and whether Git converts the line endings of the text that is there now. The
// visible ones can be from before the last keys. The caller frees the list.
LineChange *compare_with(const Buffer *old, Endings endings, size_t *count, bool *converted);
// Reads the last commit again. Call it when there may be another one.
void refresh_marks(void);
void stop_marking(void);
