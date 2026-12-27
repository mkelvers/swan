#pragma once

#include "tabs.h"

// Returns false if it isn't being saved, because the answer to a question was to cancel.
bool save_tab(Tab *tab, bool choose_path);
// After a write of its file. Saves it again if somebody asked for that meanwhile.
void go_on_saving(Tab *tab);
