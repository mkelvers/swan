#pragma once

#include <stdbool.h>

struct TSLanguage;
typedef struct {
    const char *settings; // Each is a name, a space and a value, ended by a zero. The last is empty.
    const char *rules;
    const struct TSLanguage *(*grammar)(void);
    struct TSQuery *compiled_rules;
} Language;
Language *language_for(const char *path);
// Goes through the values of a setting. The first call gets NULL as the previous one, and the last returns NULL.
const char *language_setting(const Language *language, const char *name, const char *previous);
bool language_has(const Language *language, const char *name, const char *value);
