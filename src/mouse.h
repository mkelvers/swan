#pragma once

#include <stdbool.h>

// Puts the tab back where it was. Returns false if none was moved.
bool cancel_tab_drag(void);
// Ends any drag, although the button is still down.
void stop_dragging(void);
void stop_mouse(void);

