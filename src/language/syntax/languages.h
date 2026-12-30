#pragma once

#include "platform/platform.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>

struct TSLanguage;
struct toml_datum_t;
typedef struct {
    const char *name;
    const struct toml_datum_t *settings;
    bool recipe; // Swan's own, and not from your languages.toml.
    char *folder; // Where it is installed.
    bool installed;
    atomic_bool prepared;
    struct Prepared *_Atomic ahead; // From the background, until somebody needs the language.
    const struct TSLanguage *grammar;
    struct TSQuery *rules; // NULL if the language is broken.
    unsigned char *kinds;  // What each name in the rules stands for.
} Language;
typedef struct {
    const char *git;
    const char *revision;
    const char *path;
} GrammarSource;
typedef enum {
    DOWNLOAD_FIXED,     // Always the same version, from a link.
    DOWNLOAD_GITHUB,    // A file of the newest release.
    DOWNLOAD_NPM,       // A single package, without those that it needs.
    DOWNLOAD_EXTENSION, // For VS Code, from open-vsx.org.
    DOWNLOAD_GO,        // A package that Go builds here, as its authors offer no program.
    DOWNLOAD_NODE,
} DownloadKind;
typedef struct {
    const char *name;
    DownloadKind kind;
    const char *place; // The link, repository, package or extension.
    const char *file; // In a release. {version} stands for the version, as in the program.
    const char *version; // Only of a fixed one, as is the checksum.
    const char *checksum;
    const char *program; // Where it is inside the download.
    bool needs_node;
} ServerSource;
#define PARSER_FILE "parser.so"
#define RULES_FILE "highlights.scm"
Language *languages_all(size_t *count);
Language *language_for(const char *path);
// By its name, or by the ending of its files, as people write either one in Markdown.
Language *language_called(const char *name);
bool language_source(const Language *language, GrammarSource *source);
// Returns NULL when the setting has no more values.
const char *language_setting(const Language *language, const char *name, int index);
// What language servers call it.
const char *language_id(const Language *language);
// The name of the program that understands the language, or NULL if there is none.
const char *language_server(const Language *language);
// Where that program may be on this computer already, or NULL if only a download will do.
const char *language_server_program(const Language *language);
// Returns NULL when there are no more.
const char *language_server_argument(const Language *language, int index);
// Where to download it for this computer. Returns false unless everything about it is given.
bool language_server_source(const Language *language, ServerSource *source);
// A program that the server itself runs. Returns false when there are no more.
bool language_server_need(const Language *language, int index, ServerSource *source);
// What the server is told when it starts, or NULL.
const struct toml_datum_t *language_server_options(const Language *language);
// Some suggest nothing to an editor that has no snippets.
bool language_server_wants_snippets(const Language *language);
bool is_checksum(const char *text);
// What clang calls the language, or NULL if clang isn't what compiles it.
const char *language_for_clang(const Language *language);
// The name of a header that those of the system include, or NULL when there are no more.
const char *clang_system_header(int index);
bool language_has(const Language *language, const char *name, const char *value);
// Both return NULL and give the problem if it can't be done. Any thread can call them.
const struct TSLanguage *language_load_grammar(const Language *language, char problem[ERROR_LIMIT]);
char *language_read_rules(const Language *language, size_t *length, char problem[ERROR_LIMIT]);
void language_report(const Language *language, const char *problem);
// Also tells somebody else about every problem, and not only the terminal. NULL ends that.
void languages_report_to(void (*heard)(const char *name, const char *problem));
char *path_join(const char *folder, const char *name);
