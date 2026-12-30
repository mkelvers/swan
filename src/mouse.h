#pragma once

#include <stdbool.h>

// Puts a dragged tab or dragged files back. Returns false if none had moved. Other drags go on.
bool cancel_drag(void);
// The button can still be down.
void stop_dragging(void);
void stop_mouse(void);

