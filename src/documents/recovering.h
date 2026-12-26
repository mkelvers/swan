#pragma once

#include "tabs.h"

// Writes the unsaved text of every tab to a file of its own soon, in case Swan crashes.
void schedule_recovery(void);
void drop_recovery(Tab *tab);
// Before the tab goes away.
void forget_recovery(Tab *tab);
// Offers what earlier crashes left behind, each in a tab.
void restore_orphans(void);
void stop_recovering(void);
