#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define REPLACEMENT_CHARACTER 0xFFFDu
uint32_t unicode_decode(const char *text, size_t length, size_t *size);
// Owned text with U+FFFD for every byte that isn't UTF-8, or NULL if there are none.
char *unicode_repair(const char *text, size_t length, size_t *repaired_length);
size_t unicode_cluster(const char *text, size_t length);
// How much of the text is characters that each are a cluster of their own, up to the limit or a longer run of ASCII. The
// last one is left out, as it may join with what follows.
size_t unicode_simple(const char *text, size_t length, size_t limit, size_t *columns);
// Whether a cluster always ends between these two characters, whatever comes before them.
bool unicode_breaks(uint32_t before, uint32_t after);
// Also for those that only change the text around them, such as a soft hyphen.
bool unicode_is_control(uint32_t point);
int unicode_width(const char *cluster, size_t length);
uint32_t unicode_fold(uint32_t point);
