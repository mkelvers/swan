#pragma once

#include "git/comparison.h"

// Lists what changed in all files, in a tab of its own.
void show_changes(Since since);
// Call it before the window is drawn. A list of changes that has just come into sight may be out of date.
void follow_changes(void);
// Lists the changes again if they are in sight. Call it when a file or the last commit may have changed.
void refresh_changes(void);
// Call it before Swan quits. Nothing of it stays on the disk.
void leave_changes(void);
void stop_changes(void);
