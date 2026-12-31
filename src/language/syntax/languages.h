#pragma once

#include "editor/text/buffer.h"
#include "platform/platform.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>

struct TSLanguage;
struct toml_datum_t;
typedef struct {
    const char *name;
    const struct toml_datum_t *settings;
    bool recipe;
    char *folder;
    bool installed;
    atomic_bool prepared;
    struct Prepared *_Atomic ahead; // From the background, until somebody needs the language.
    const struct TSLanguage *grammar;
    struct TSQuery *rules; // NULL if the language is broken.
    unsigned char *kinds;
} Language;
typedef struct {
    const char *git;
    const char *revision;
    const char *path;
} GrammarSource;
typedef enum {
    DOWNLOAD_FIXED,
    DOWNLOAD_GITHUB,
    DOWNLOAD_NPM,
    DOWNLOAD_EXTENSION,
    DOWNLOAD_GO,
    DOWNLOAD_NODE,
} DownloadKind;
typedef struct {
    const char *name;
    DownloadKind kind;
    const char *place;
    const char *file; // {version} stands for the version, as in the program.
    const char *version; // Only checked and used for DOWNLOAD_FIXED, as is the checksum.
    const char *checksum;
    const char *program;
    bool needs_node;
} ServerSource;
#define PARSER_FILE "parser.so"
#define RULES_FILE "highlights.scm"
Language *languages_all(size_t *count);
Language *language_for(const char *path);
// Also knows a script without an ending, by its first line.
Language *language_of(const char *path, const Buffer *text);
Language *language_called(const char *name);
bool language_source(const Language *language, GrammarSource *source);
// NULL after the last one.
const char *language_setting(const Language *language, const char *name, int index);
const char *language_id(const Language *language);
// NULL if the language has none.
const char *language_server(const Language *language);
// NULL if only a download will do.
const char *language_server_program(const Language *language);
// NULL after the last one.
const char *language_server_argument(const Language *language, int index);
// Returns false unless everything about the download is given.
bool language_server_source(const Language *language, ServerSource *source);
bool language_server_need(const Language *language, int index, ServerSource *source);
const struct toml_datum_t *language_server_options(const Language *language);
// Some suggest nothing to an editor that has no snippets.
bool language_server_wants_snippets(const Language *language);
bool is_checksum(const char *text);
// What clang calls the language, or NULL if clang isn't what compiles it.
const char *language_for_clang(const Language *language);
// Swan's own data. NULL when there are no more.
const char *clang_setting(const char *key, int index);
bool language_has(const Language *language, const char *name, const char *value);
// Both return NULL and give the problem if it can't be done. Any thread can call them.
const struct TSLanguage *language_load_grammar(const Language *language, char problem[ERROR_LIMIT]);
char *language_read_rules(const Language *language, size_t *length, char problem[ERROR_LIMIT]);
void language_report(const Language *language, const char *problem);
// Tells it about every later problem. NULL ends that.
void languages_report_to(void (*heard)(const char *name, const char *problem));
char *path_join(const char *folder, const char *name);
