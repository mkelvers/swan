#pragma once

#include "documents/tabs.h"

void start_settings(void);
void check_settings(void);
void open_settings(void);
// The file changes a moment later.
void zoom_to(float size);
// For when Swan quits. Blocks for the disk. If the file is already being written, it saves nothing yet: either
// is_saving_zoom returns true, or the tab of the file is being saved.
void save_zoom(void);
bool is_saving_zoom(void);
// If the new size is being written to the file of this tab, saves the tab after that and returns true.
bool wait_for_zoom(Tab *tab);
void stop_settings(void);
