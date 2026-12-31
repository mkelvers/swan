#pragma once

#include "documents/tabs.h"
#include "generated/view_settings.h"

void start_settings(void);
void check_settings(void);
void open_settings(void);
// With these three, the file changes a moment later. A preview ends with the choice.
void choose_theme(const char *name);
void choose_appearance(AppearanceSetting appearance);
void zoom_to(float size);
// For when Swan quits. Blocks for the disk. If the file is already being written, it saves nothing yet: either
// is_saving_settings returns true, or the tab of the file is being saved.
void save_settings(void);
bool is_saving_settings(void);
// If Swan is writing the file of this tab, saves the tab after that and returns true.
bool wait_for_settings(Tab *tab);
// Call it before a tab is saved. Its text may lack a choice that is in the file already.
void complete_settings(Tab *tab);
// Call it when a tab has got the text of its file.
void settings_reloaded(Tab *tab);
void stop_settings(void);
