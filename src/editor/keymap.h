#pragma once

#include "commands.h"
#include "platform/platform.h"

// Replaces the keys with those of a text like resources/keys/mac.toml, which stays the caller's. Returns false and
// changes nothing if something in it is wrong. Without a call, Swan reads that file when it first needs a key.
bool keymap_read(const char *text, size_t length, char problem[ERROR_LIMIT]);
Command keymap_command(uint32_t key, unsigned modifiers, bool *extend);
// Returns the first shortcut in the command's list.
bool keymap_shortcut(Command command, uint32_t *key, unsigned *modifiers);
