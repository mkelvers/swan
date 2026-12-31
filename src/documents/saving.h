#pragma once

#include "tabs.h"

// Saves in the background, and can ask the user first. Returns false if it isn't being saved, and the tab can be gone
// then.
bool save_tab(Tab *tab, bool choose_path);
// Call it after its file was written.
void go_on_saving(Tab *tab);
// Call it after a deletion.
void save_waiting_tabs(void);
