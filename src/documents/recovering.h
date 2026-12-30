#pragma once

#include "tabs.h"

void schedule_recovery(void);
void drop_recovery(Tab *tab);
// Call it after the file has got another path, because the recovery file has it too.
void outdate_recovery(Tab *tab);
// NULL if there is no place for it.
RecoveryJob *copy_for_save(Tab *tab);
void drop_copy(const RecoveryJob *copy);
void recover_from_copy(Tab *tab, const RecoveryJob *copy);
// Call it before the tab goes away.
void forget_recovery(Tab *tab);
// Blocks until the user has answered.
void restore_orphans(void);
void stop_recovering(void);
