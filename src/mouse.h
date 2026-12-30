#pragma once

#include <stdbool.h>

// Returns false if no tab or file had moved. Other drags go on.
bool cancel_drag(void);
void stop_dragging(void);
void stop_mouse(void);

