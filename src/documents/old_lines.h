#pragma once

#include "view/draw.h"

// Shows what was there before a change, above the lines that are there now. Each tab can have one change open.
typedef struct OldLines OldLines;
void old_lines_free(OldLines *old);
void old_lines_language_installed(OldLines *old, const char *path);
// The rest is for the current tab.
bool over_change(float x, float y);
// Opens the change whose bar is there, or closes it again.
void click_change(float x, float y);
// Call it before the document is drawn. The open change follows the text.
void prepare_changes(DrawOptions *options);
// The button of the open change.
bool over_restore(float x, float y);
void point_at_restore(bool pointed);
void click_restore(void);
// Puts the old lines back for each change that the selection touches, as one edit.
void restore_changes(void);
