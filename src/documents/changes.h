#pragma once

#include "git/comparison.h"

void show_changes(Since since);
// Call it before the window is drawn, because a list of changes that has just come into sight may be out of date.
void follow_changes(void);
// Call it when a file or the last commit may have changed. Does nothing if no list of changes is in sight.
void refresh_changes(void);
void stop_changes(void);
