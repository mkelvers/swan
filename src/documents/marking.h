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
    bool ready;        // Before the first list for the file, the list is empty and `old` is NULL.
} Marks;
// Finds the marks of the current tab in the background, and redraws the window once it has them. Until then it returns
// the last ones, or none after a change of tab. The list and the old text can be freed by the next call or before the
// next frame, so copy what you keep.
Marks visible_marks(void);
// Compares with the text as it is right now, while the visible marks can be from before the last keys. The caller frees
// the list. `converted` says whether Git makes "\n" of the "\r\n" in the current text, so old lines need the line
// endings of the document again.
LineChange *compare_with(const Buffer *old, Endings endings, size_t *count, bool *converted);
// Call it when there may be another commit.
void refresh_marks(void);
void stop_marking(void);
