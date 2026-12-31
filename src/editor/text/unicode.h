#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define REPLACEMENT_CHARACTER 0xFFFDu
uint32_t unicode_decode(const char *text, size_t length, size_t *size);
// Puts U+FFFD in the place of every byte that isn't UTF-8. Returns NULL if there are none. The caller frees it.
char *unicode_repair(const char *text, size_t length, size_t *repaired_length);
size_t unicode_cluster(const char *text, size_t length);
// Leaves out the last character, because it may join with what follows.
size_t unicode_simple(const char *text, size_t length, size_t limit, size_t *columns);
// False can also mean that it depends on what comes before them.
bool unicode_breaks(uint32_t before, uint32_t after);
bool unicode_is_control(uint32_t point);
int unicode_width(const char *cluster, size_t length);
uint32_t unicode_fold(uint32_t point);
