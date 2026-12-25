#pragma once

typedef struct {
    const char *const *endings;
    const char *unpaired; // Opening characters that get no closing one.
    const struct TSLanguage *(*grammar)(void);
    const char *rules;
    struct TSQuery *compiled_rules;
} Language;
Language *language_for(const char *path);
