#pragma once

#include <stdbool.h>

// Shows the start view if there is nothing else to show, which means no workspace and no open file. Otherwise hides it.
void update_start(void);
bool is_starting(void);
void update_title(void);
void stop_starting(void);
