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
// What a popup shows. Each byte of the text has a look.
typedef struct {
    char *text;
    unsigned char *looks;
    size_t length;
    size_t capacity;
    NoteCode *codes;
    size_t code_count;
} Note;
void note_add(Note *note, const char *text, size_t length, unsigned look);
// Also gives it the colours of the language, unless that is NULL.
void note_add_code(Note *note, const char *text, size_t length, unsigned look, Language *language);
// The code in it is in another language now.
void note_change_language(Note *note, Language *language);
Kind note_kind_at(const Note *note, size_t offset);
void note_free(Note *note);
