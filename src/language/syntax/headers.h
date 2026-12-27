#pragma once

#include "editor/text/buffer.h"
#include "languages.h"

#include <stdint.h>

// What a file is written in. The name of a header doesn't tell C from Objective-C, so its text decides.
typedef struct {
    Language *language; // NULL if Swan doesn't know it.
    uint64_t imports; // Stands for the names of the headers that decided it, or 0 if none did.
} FileLanguage;
// Give it what it was before an edit, so that it only reads what the header imports if that has changed. NULL makes sure.
FileLanguage language_in(const char *path, const Buffer *text, const FileLanguage *before);
Language *language_in_bytes(const char *path, const char *text, size_t length);
bool in_word(char byte);
// Where a comment, a string or a character that begins at the offset ends, or the offset itself.
size_t skip_quiet(const char *text, size_t length, size_t offset);
