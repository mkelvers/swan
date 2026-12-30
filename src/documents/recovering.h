#pragma once

#include "tabs.h"

// Soon writes the unsaved text of every tab to a recovery file.
void schedule_recovery(void);
void drop_recovery(Tab *tab);
// Call it before the tab goes away.
void forget_recovery(Tab *tab);
// Asks about what earlier crashes left behind, and blocks until the user has answered.
void restore_orphans(void);
void stop_recovering(void);
