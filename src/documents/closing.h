#pragma once

#include "tabs.h"

// Each asks once about all the unsaved changes that would be lost. If they have to be saved first, it goes on by
// itself afterwards.
void change_workspace(const char *folder);
void close_workspace(void);
void close_tab(Tab *tab);
// Asks about the current tab, and saves it if that is the answer. Returns false if its text has to stay.
bool may_discard(void);
void after_saving(bool succeeded);
void stop_closing(void);
