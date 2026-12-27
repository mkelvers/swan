#pragma once

#include "editor/text/buffer.h"
#include "languages.h"

#include <stdint.h>

// What a file is written in. The name of a header doesn't tell C from Objective-C, so its text decides.
typedef struct {
    Language *language; // NULL if Swan doesn't know it.
    uint64_t imports; // Stands for the names of the headers that decided it, or 0 if none did.
    bool project; // What is known about the project decides it, or would.
} FileLanguage;
// Give it what it was before an edit, so that it only reads what the header imports if that has changed. NULL makes sure.
// Call it on the main thread. If it depends on a framework that wasn't read yet, that is done in the background.
FileLanguage language_in(const char *path, const Buffer *text, const FileLanguage *before);
// Tells when such a framework was read, so that the language can be another one now. NULL ends that.
void headers_report_to(void (*heard)(void));
struct ProjectHeaders;
// Where language_in finds the headers that aren't beside the one that imports them. NULL ends that.
void headers_look_in(const struct ProjectHeaders *project);
// Objective-C if the path is one of a header that could be in it, or else NULL.
Language *language_with_objc(const char *path);
typedef struct {
    char quote; // " or <
    bool import; // And not #include.
    const char *name; // Without the quotes.
    size_t length;
} Import;
typedef struct {
    Import *items; // Their names are in the text that they were found in. The caller frees the list.
    size_t count;
    size_t capacity;
} Imports;
void imports_add(Imports *imports, Import import);
// Whether there is some Objective-C in the text itself. If not, what it imports that can bring some is added.
bool has_objc(const char *text, size_t length, Imports *imports);
// The path of a name counted from the folder of a file.
char *path_beside(const char *file, const char *name, size_t length);
// The text begins after the #. Returns false if it doesn't import anything.
bool read_import(const char *text, size_t length, Import *import);
// Whether what comes after an @ makes it Objective-C.
bool begins_objc(const char *text, size_t length);
size_t skip_spaces(const char *text, size_t length, size_t offset);
bool in_word(char byte);
// Where a comment, a string or a character that begins at the offset ends, or the offset itself.
size_t skip_quiet(const char *text, size_t length, size_t offset);
