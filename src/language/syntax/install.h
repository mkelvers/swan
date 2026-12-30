#pragma once

#include <stddef.h>

// Works in the background. `progress` gets the index of the one that begins, and `count` at the end, even if there was
// nothing to do.
void install_languages(void (*installed)(void), void (*progress)(size_t current, size_t count));
