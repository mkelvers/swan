#pragma once

#include <stdbool.h>
#include <stddef.h>

struct TSLanguage;
typedef struct {
    char *folder;
    char *settings; // Each is a name, a space and a value, ended by a zero.
    size_t settings_length;
    bool prepared;
    const struct TSLanguage *grammar;
    struct TSQuery *rules; // NULL if the language is broken.
    unsigned char *kinds;  // What each name in the rules stands for.
} Language;
Language *language_for(const char *path);
// Goes through the values of a setting. The first call gets NULL as the previous one, and the last returns NULL.
const char *language_setting(const Language *language, const char *name, const char *previous);
bool language_has(const Language *language, const char *name, const char *value);
// Both return NULL and report the problem if it can't be done.
const struct TSLanguage *language_load_grammar(const Language *language);
char *language_read_rules(const Language *language, size_t *length);
void language_report(const Language *language, const char *problem);
