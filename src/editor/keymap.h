#pragma once

#include "commands.h"

#include <stdint.h>

Command keymap_command(uint32_t key, unsigned modifiers, bool *extend);
bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers);
