#pragma once

#include <stdbool.h>

// Puts the tab or the files back where they were. Returns false if none were moved.
bool cancel_drag(void);
// Ends any drag, although the button is still down.
void stop_dragging(void);
void stop_mouse(void);

