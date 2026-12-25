#pragma once

#include <stdbool.h>

bool cursor_visible(void);
void restart_blink(void);
void set_active(bool active);
bool is_active(void);
// Typing ends by itself after a short pause.
void set_typing(bool typing);
bool is_typing(void);
void stop_blinking(void);

