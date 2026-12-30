#pragma once

#include "view/draw.h"

typedef struct OldLines OldLines;
void old_lines_free(OldLines *old);
void old_lines_language_installed(OldLines *old, const char *path);
// The rest is for the current tab.
bool over_change(float x, float y);
void click_change(float x, float y);
// Call it before the document is drawn, so that the open change follows the text.
void prepare_changes(DrawOptions *options);
bool over_restore(float x, float y);
void point_at_restore(bool pointed);
void click_restore(void);
// For each change that the selection touches, as one step to undo.
void restore_changes(void);
