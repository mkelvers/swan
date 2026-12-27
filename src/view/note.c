#include "note.h"

#include "editor/text/allocate.h"

#include <string.h>

void note_add(Note *note, const char *text, size_t length, unsigned look) {
    if (note->length + length > note->capacity) {
        note->capacity = note->capacity * 2 + length + 256;
        note->text = reallocate(note->text, note->capacity);
        note->looks = reallocate(note->looks, note->capacity);
    }

    if (length > 0) {
        memcpy(note->text + note->length, text, length);
        memset(note->looks + note->length, (int)look, length);
        note->length += length;
    }
}

void note_add_code(Note *note, const char *text, size_t length, unsigned look, Language *language) {
    if (length == 0) {
        return;
    }

    char *bytes = allocate(length);
    memcpy(bytes, text, length);
    Buffer *buffer = buffer_new(bytes, length);
    Syntax *syntax = syntax_open(language, buffer);
    buffer_free(buffer);

    if (syntax) {
        note->codes = reallocate(note->codes, (note->code_count + 1) * sizeof *note->codes);
        note->codes[note->code_count++] = (NoteCode){note->length, note->length + length, syntax};
    }

    note_add(note, text, length, look);
}

Kind note_kind_at(const Note *note, size_t offset) {
    for (size_t i = 0; i < note->code_count; i++) {
        const NoteCode *code = &note->codes[i];

        if (offset >= code->start && offset < code->end) {
            return syntax_kind_at(code->syntax, offset - code->start);
        }
    }

    return KIND_TEXT;
}

void note_free(Note *note) {
    for (size_t i = 0; i < note->code_count; i++) {
        syntax_close(note->codes[i].syntax);
    }

    free(note->text);
    free(note->looks);
    free(note->codes);
    *note = (Note){0};
}
