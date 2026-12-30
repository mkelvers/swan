#pragma once

#include <stdbool.h>

// Puts what is being dragged back where it was. Returns false if nothing had moved.
bool cancel_drag(void);
// The button can still be down.
void stop_dragging(void);
void stop_mouse(void);

