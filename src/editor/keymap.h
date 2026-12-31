#pragma once

#include "commands.h"
#include "platform/platform.h"

// The text stays the caller's. Returns false and changes nothing if something in it is wrong.
bool keymap_read(const char *text, size_t length, char problem[ERROR_LIMIT]);
Command keymap_command(uint32_t key, unsigned modifiers, bool *extend);
bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers);
