#pragma once

#include <stdbool.h>

// Shows the start view if there is no workspace and no open file, or else hides it.
void update_start(void);
bool is_starting(void);
void update_title(void);
void stop_starting(void);
