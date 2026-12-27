#pragma once

#include "git/lines.h"

// The lines of the current tab that differ from the last commit. They are found in the background after the text has
// changed or another tab has come, which redraws the window. Until then it returns the ones from before.
const LineChange *visible_marks(size_t *count);
// Reads the last commit again. Call it when there may be another one.
void refresh_marks(void);
void stop_marking(void);
