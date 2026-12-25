#pragma once

#include "commands.h"

#include <stdint.h>

// Finds the command for a key. Shift with a movement key sets `extend`.
Command keymap_command(uint32_t key, unsigned modifiers, bool *extend);

// Finds the main shortcut of a command, for showing in menus.
bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers);
