#pragma once

#include <stddef.h>

// Installs what languages.toml has and this computer hasn't, one at a time in the background. Tells which one of
// them it begins with, and the count itself at the end, also if there was nothing to do.
void install_languages(void (*installed)(void), void (*progress)(size_t current, size_t count));
