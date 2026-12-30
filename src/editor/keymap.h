#pragma once

#include "commands.h"
#include "platform/platform.h"

// Replaces the keys with those of a text like resources/keys/mac.toml, unless something in it is wrong. Swan reads that
// file itself, the first time that it needs a key.
bool keymap_read(const char *text, size_t length, char problem[ERROR_LIMIT]);
Command keymap_command(uint32_t key, unsigned modifiers, bool *extend);
// The first shortcut in the command's list.
bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers);
