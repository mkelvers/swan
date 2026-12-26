#include "languages.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <stdint.h>
#include <string.h>
#include <tomlc17.h>

static Language *languages;
static size_t language_count;
static toml_datum_t servers;

static char *join(const char *first, const char *between, const char *second) {
    size_t size = strlen(first) + strlen(between) + strlen(second) + 1;
    char *joined = allocate(size);
    snprintf(joined, size, "%s%s%s", first, between, second);

    return joined;
}

char *path_join(const char *folder, const char *name) {
    return join(folder, "/", name);
}

static bool file_exists(const char *folder, const char *name) {
    char *path = path_join(folder, name);
    bool exists = platform_stamp(path).file != 0;
    free(path);

    return exists;
}

static bool read_file(const char *folder, const char *name, char **text, size_t *length, char error[ERROR_LIMIT]) {
    FileStamp stamp;
    char *path = path_join(folder, name);
    bool succeeded = platform_read(path, text, length, &stamp, error);
    free(path);

    return succeeded;
}

static const char *text_in(toml_datum_t table, const char *key) {
    toml_datum_t value = toml_get(table, key);

    return value.type == TOML_STRING ? value.u.s : NULL;
}

bool language_source(const Language *language, GrammarSource *source) {
    toml_datum_t grammar = toml_get(*language->settings, "grammar");
    *source = (GrammarSource){text_in(grammar, "git"), text_in(grammar, "rev"), text_in(grammar, "path")};
    source->revision = source->revision ? source->revision : "HEAD";

    return source->git;
}

static void add_language(const char *data, const char *name, const toml_datum_t *settings) {
    Language language = {.name = name, .settings = settings};
    GrammarSource source;

    if (settings->type != TOML_TABLE || !language_source(&language, &source)) {
        return;
    }

    char *folder = join(name, "-", source.revision);
    char *all = path_join(data, "Languages");
    language.folder = path_join(all, folder);
    language.installed = file_exists(language.folder, PARSER_FILE);
    free(folder);
    free(all);
    languages[language_count++] = language;
}

static void read_languages(void) {
    char *config = platform_config_folder();
    char *data = platform_data_folder();
    char *text;
    size_t length;
    char error[ERROR_LIMIT];
    toml_datum_t table = {0};

    // The languages keep pointing into the result, so it is never freed.
    if (config && data && read_file(config, "languages.toml", &text, &length, error)) {
        toml_result_t result = toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);
        free(text);

        if (result.ok) {
            table = toml_get(result.toptab, "language");
            servers = toml_get(result.toptab, "server");
        } else {
            fprintf(stderr, "swan: languages.toml: %s\n", result.errmsg);
        }
    }

    int count = table.type == TOML_TABLE ? table.u.tab.size : 0;
    languages = allocate((size_t)count * sizeof *languages);

    for (int i = 0; i < count; i++) {
        add_language(data, table.u.tab.key[i], &table.u.tab.value[i]);
    }

    free(config);
    free(data);
}

Language *languages_all(size_t *count) {
    if (!languages) {
        read_languages();
    }

    *count = language_count;

    return languages;
}

static const char *text_at(toml_datum_t values, int index) {
    if (values.type != TOML_ARRAY || index >= values.u.arr.size) {
        return NULL;
    }

    return values.u.arr.elem[index].type == TOML_STRING ? values.u.arr.elem[index].u.s : "";
}

const char *language_setting(const Language *language, const char *name, int index) {
    return text_at(toml_get(*language->settings, name), index);
}

const char *language_server(const Language *language, int index) {
    const char *name = text_in(*language->settings, "server");

    return name ? text_at(toml_get(toml_get(servers, name), "run"), index) : NULL;
}

static bool is_checksum(const char *text) {
    return strlen(text) == 64 && strspn(text, "0123456789abcdefABCDEF") == 64;
}

// Returns NULL unless it is a package from npm itself in one exact version, such as "@scope/name@1.2.3". Anything else
// that npm takes, such as a folder, a link or "latest", could be something new each time.
static const char *package_version(const char *package) {
    const char *at = strrchr(package, '@');
    const char *slash = strchr(package, '/');
    int parts[3];

    if (!at || at == package || strspn(package, "abcdefghijklmnopqrstuvwxyz0123456789-_./@") < (size_t)(at - package) ||
        strchr("-_./", *package) || (slash != NULL) != (*package == '@') || (slash && strchr(slash + 1, '/'))) {
        return NULL;
    }

    bool exact = sscanf(at + 1, "%9d.%9d.%9d", &parts[0], &parts[1], &parts[2]) == 3;
    size_t length = strspn(at + 1, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-+.");

    return exact && at[1] >= '0' && at[1] <= '9' && !at[1 + length] ? at + 1 : NULL;
}

bool language_server_source(const Language *language, ServerSource *source) {
    const char *name = text_in(*language->settings, "server");

    if (!name) {
        return false;
    }

    toml_datum_t server = toml_get(servers, name);
    toml_datum_t download = toml_get(toml_get(server, "download"), platform_name());
    const char *package = text_in(server, "npm");

    if (package) {
        *source = (ServerSource){.name = name,
                                 .version = package_version(package),
                                 .package = package,
                                 .program = language_server(language, 0)};

        return source->version && source->program;
    }

    *source = (ServerSource){.name = name,
                             .version = text_in(server, "version"),
                             .url = text_in(download, "url"),
                             .checksum = text_in(download, "sha256"),
                             .program = text_in(download, "program")};
    source->program = source->program ? source->program : name;

    return source->version && source->url && source->checksum && is_checksum(source->checksum);
}

bool language_has(const Language *language, const char *name, const char *value) {
    const char *found;

    for (int i = 0; (found = language_setting(language, name, i)); i++) {
        if (*found && strcmp(found, value) == 0) {
            return true;
        }
    }

    return false;
}

static bool matches(const char *pattern, const char *file) {
    if (*pattern != '*') {
        return strcmp(pattern, file) == 0;
    }

    size_t length = strlen(file);
    size_t size = strlen(pattern + 1);

    return length > size && strcmp(file + length - size, pattern + 1) == 0;
}

Language *language_for(const char *path) {
    size_t count;
    Language *all = languages_all(&count);
    const char *slash = strrchr(path, '/');

    for (size_t i = 0; i < count; i++) {
        const char *pattern;

        for (int j = 0; (pattern = language_setting(&all[i], "files", j)); j++) {
            if (matches(pattern, slash ? slash + 1 : path)) {
                return &all[i];
            }
        }
    }

    return NULL;
}

void language_report(const Language *language, const char *problem) {
    fprintf(stderr, "swan: %s: %s\n", language->name, problem);
}

const struct TSLanguage *language_load_grammar(const Language *language) {
    char error[ERROR_LIMIT] = "The grammar is empty.";
    char *path = path_join(language->folder, PARSER_FILE);
    char *function = join("tree_sitter", "_", language->name);
    PlatformFunction found = platform_load(path, function, error);
    const struct TSLanguage *grammar = found ? ((const struct TSLanguage *(*)(void))found)() : NULL;
    free(path);
    free(function);

    if (!grammar) {
        language_report(language, error);
    }

    return grammar;
}

// Your own rules win over those that came with the grammar.
char *language_read_rules(const Language *language, size_t *length) {
    char *config = platform_config_folder();
    char *queries = config ? join(config, "/queries/", language->name) : NULL;
    char *rules = NULL;
    char error[ERROR_LIMIT];

    if (!(queries && read_file(queries, RULES_FILE, &rules, length, error)) &&
        !read_file(language->folder, RULES_FILE, &rules, length, error)) {
        language_report(language, "It has no " RULES_FILE ".");
    }

    free(config);
    free(queries);

    return rules;
}
