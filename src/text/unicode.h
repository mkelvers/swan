#pragma once

#include <stddef.h>
#include <stdint.h>

#define REPLACEMENT_CHARACTER 0xFFFDu

// Reads one code point. A byte that isn't valid UTF-8 reads as the replacement
// character with size 1, so damaged files stay editable and keep their bytes.
uint32_t unicode_decode(const char *text, size_t length, size_t *size);

// The size of the first grapheme cluster: what a person sees as one character.
size_t unicode_cluster(const char *text, size_t length);

// How many columns a cluster takes up, 1 or 2. Tabs are up to the caller.
int unicode_width(const char *cluster, size_t length);

// Maps upper and lower case to the same code point.
uint32_t unicode_fold(uint32_t point);
