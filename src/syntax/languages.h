#pragma once

typedef struct {
    const char *const *endings;
    const struct TSLanguage *(*grammar)(void);
    const char *rules;
    struct TSQuery *compiled_rules;
} Language;
Language *language_for(const char *path);
