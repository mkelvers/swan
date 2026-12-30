#pragma once

#include <stdbool.h>

// Since the last call for the same folder. Git gives the shared part of a split index a new time whenever it reads it,
// and only that is no change. Also true if it can't tell. Call it on the main thread.
bool git_folder_differs(const char *folder);
void git_folders_forget(void);
