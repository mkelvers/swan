#pragma once

#include <stdbool.h>

// Writes the unsaved text to a file of its own soon, in case Swan crashes.
void schedule_recovery(void);
void drop_recovery(void);
// Offers what an earlier crash left behind. Returns true if it was opened.
bool restore_orphan(void);
void stop_recovering(void);

