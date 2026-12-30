#pragma once

#include "git/comparison.h"

void show_changes(Since since);
// Call it before the window is drawn.
void follow_changes(void);
// Call it when a file or the last commit may have changed.
void refresh_changes(void);
void stop_changes(void);
