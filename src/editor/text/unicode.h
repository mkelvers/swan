#pragma once

#include <stddef.h>
#include <stdint.h>

#define REPLACEMENT_CHARACTER 0xFFFDu
uint32_t unicode_decode(const char *text, size_t length, size_t *size);
// Owned text with U+FFFD for every byte that isn't UTF-8, or NULL if there are none.
char *unicode_repair(const char *text, size_t length, size_t *repaired_length);
size_t unicode_cluster(const char *text, size_t length);
int unicode_width(const char *cluster, size_t length);
uint32_t unicode_fold(uint32_t point);
