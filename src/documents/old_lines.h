#pragma once

#include "view/draw.h"

// Shows what was there before a change, above the lines that are there now. Only one change is open at a time.
bool over_change(float x, float y);
// Opens the change whose bar is there, or closes it again.
void click_change(float x, float y);
// Call it before the document is drawn. The open change follows the text.
void prepare_changes(DrawOptions *options);
void close_old_lines(void);
// Puts the old lines back for each change that the selection touches, as one edit.
void restore_changes(void);
void stop_old_lines(void);
