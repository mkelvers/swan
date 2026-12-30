#pragma once

#include <stdbool.h>

// Whether something directly in a folder of Git may have changed since this was last asked about it. Git gives the shared
// part of a split index a new time whenever it reads it, and only that is no change. Call it on the main thread.
bool git_folder_differs(const char *folder);
void git_folders_forget(void);
