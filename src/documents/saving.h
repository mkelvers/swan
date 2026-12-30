#pragma once

#include "tabs.h"

// Saves in the background. It can ask the user first, and returns false if the answer was to cancel. The tab can be
// gone then.
bool save_tab(Tab *tab, bool choose_path);
// Call it after its file was written.
void go_on_saving(Tab *tab);
