#pragma once

#include "editor/text/buffer.h"
#include "git/endings.h"
#include "git/lines.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const LineChange *list;
    size_t count;
    const Buffer *old; // The text from the last commit. NULL if it has none, or if it isn't known yet.
    Endings endings;   // What Git does with the line endings of the current text.
    uint64_t version;
    bool ready;
} Marks;
// Works in the background, and redraws the window when it is done. Until then it returns the last marks, or none after
// a change of tab. The next call can free the list and the old text.
Marks visible_marks(void);
// Compares with the text as it is now, while the visible marks can be from before the last keys. The caller frees the
// list. `converted` means that old lines need the line endings of the document again.
LineChange *compare_with(const Buffer *old, Endings endings, size_t *count, bool *converted);
// Call it when there may be another commit.
void refresh_marks(void);
void stop_marking(void);
