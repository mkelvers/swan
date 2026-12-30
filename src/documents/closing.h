#pragma once

#include "tabs.h"

// These ask once about all unsaved changes that would be lost. If they have to be saved first, the rest happens after
// this returns.
void change_workspace(const char *folder);
void close_workspace(void);
void close_tab(Tab *tab);
// Asks about the current tab. Returns false if its text has to stay, also while it is being saved.
bool may_discard(void);
void after_saving(bool succeeded);
void stop_closing(void);
