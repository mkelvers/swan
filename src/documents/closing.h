#pragma once

#include "tabs.h"

// The rest can happen after these return, once the changes are saved.
void change_workspace(const char *folder);
void close_workspace(void);
void close_tab(Tab *tab);
// Asks the user. Returns false as well while the text is being saved.
bool may_discard(void);
void after_saving(bool succeeded);
void stop_closing(void);
