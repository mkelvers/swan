#pragma once

#include <stdbool.h>
#include <stddef.h>

struct TSLanguage;
struct toml_datum_t;
typedef struct {
    const char *name;
    const struct toml_datum_t *settings;
    char *folder; // Where it is installed.
    bool installed;
    bool prepared;
    const struct TSLanguage *grammar;
    struct TSQuery *rules; // NULL if the language is broken.
    unsigned char *kinds;  // What each name in the rules stands for.
} Language;
typedef struct {
    const char *git;
    const char *revision;
    const char *path;
} GrammarSource;
// It has either a package, or a link and a checksum.
typedef struct {
    const char *name;
    const char *version;
    const char *package; // From npm, with its version.
    const char *url;
    const char *checksum;
    const char *program; // Where it is inside the download, or the command of the package.
} ServerSource;
#define PARSER_FILE "parser.so"
#define RULES_FILE "highlights.scm"
Language *languages_all(size_t *count);
Language *language_for(const char *path);
bool language_source(const Language *language, GrammarSource *source);
// Returns NULL when the setting has no more values.
const char *language_setting(const Language *language, const char *name, int index);
// The program that understands the language, and then its arguments. Returns NULL when there are no more.
const char *language_server(const Language *language, int index);
// Where to download it for this computer. Returns false unless everything about it is given.
bool language_server_source(const Language *language, ServerSource *source);
bool language_has(const Language *language, const char *name, const char *value);
// Both return NULL and report the problem if it can't be done.
const struct TSLanguage *language_load_grammar(const Language *language);
char *language_read_rules(const Language *language, size_t *length);
void language_report(const Language *language, const char *problem);
char *path_join(const char *folder, const char *name);
