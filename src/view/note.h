#pragma once

#include "language/syntax/syntax.h"

typedef enum {
    LOOK_BOLD = 1,
    LOOK_MUTED = 2,
    LOOK_BOX = 4,    // Code in a sentence.
    LOOK_BLOCK = 8,  // Whole lines of code, with their line breaks.
    LOOK_RULE = 16,  // An empty line that is drawn as a rule.
} Look;
typedef struct {
    size_t start;
    size_t end;
    Syntax *syntax;
} NoteCode;
// The text doesn't end with a zero byte. Each of its bytes has a look.
typedef struct {
    char *text;
    unsigned char *looks;
    size_t length;
    size_t capacity;
    NoteCode *codes;
    size_t code_count;
} Note;
void note_add(Note *note, const char *text, size_t length, unsigned look);
// The path only says which language the code is in.
void note_add_code(Note *note, const char *text, size_t length, unsigned look, const char *path);
Kind note_kind_at(const Note *note, size_t offset);
void note_free(Note *note);
