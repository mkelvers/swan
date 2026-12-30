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
    uint64_t version;  // Changes with every list.
    bool ready;        // False until the first list for the file is there. Nothing else here means anything before that.
} Marks;
// Finds the marks of the current tab in the background, and redraws the window once it has them. Until then it returns
// the last ones. Don't keep the list, because it is freed when there is a newer one.
Marks visible_marks(void);
// Compares with the text as it is right now, while the visible marks can be from before the last keys. The caller frees
// the list.
LineChange *compare_with(const Buffer *old, Endings endings, size_t *count, bool *converted);
// Call it when there may be another commit.
void refresh_marks(void);
void stop_marking(void);
