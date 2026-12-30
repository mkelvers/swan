#pragma once

#include "documents/tabs.h"

void start_settings(void);
void check_settings(void);
// Makes the file if there is none.
void open_settings(void);
// The file changes a moment later.
void zoom_to(float size);
// For when Swan quits. Blocks for the disk, unless an earlier write is still running. Then is_saving_zoom returns true.
void save_zoom(void);
bool is_saving_zoom(void);
// If the new size is being written to the file of this tab, saves the tab after that and returns true.
bool wait_for_zoom(Tab *tab);
void stop_settings(void);
