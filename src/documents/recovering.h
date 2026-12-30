#pragma once

#include "tabs.h"

// Soon writes the unsaved text of every tab to a recovery file.
void schedule_recovery(void);
void drop_recovery(Tab *tab);
// Once the file has another path, which the recovery file has in it.
void outdate_recovery(Tab *tab);
// A copy of the text that is being saved, apart from the recovery file of the tab, because typing and undo change that.
// Returns NULL if there is no place for it.
RecoveryJob *copy_for_save(Tab *tab);
void drop_copy(const RecoveryJob *copy);
void recover_from_copy(Tab *tab, const RecoveryJob *copy);
// Before the tab goes away.
void forget_recovery(Tab *tab);
// Asks about what earlier crashes left behind, and blocks until the user has answered.
void restore_orphans(void);
void stop_recovering(void);
