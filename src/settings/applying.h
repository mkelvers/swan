#pragma once

#include "documents/tabs.h"

// Reads the settings file, and follows it from then on.
void start_settings(void);
// Applies the file if it has changed.
void check_settings(void);
// Makes a new file if there is none.
void open_settings(void);
// Changes the size of the text at once, and the file soon after.
void zoom_to(float size);
// Changes the file now if it has to be, and waits for the disk. For when Swan quits.
void save_zoom(void);
bool is_saving_zoom(void);
// If the new size is being written to the file of this tab, the tab is saved after that. Otherwise returns false.
bool wait_for_zoom(Tab *tab);
void stop_settings(void);
