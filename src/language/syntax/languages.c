#include "languages.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <stdint.h>
#include <string.h>
#include <tomlc17.h>

static Language *languages;
static size_t language_count;
static toml_datum_t own;
static toml_datum_t recipes;
static void (*heard_problem)(const char *name, const char *problem);

static void report(const char *name, const char *problem) {
    fprintf(stderr, "swan: %s: %s\n", name, problem);

    if (heard_problem) {
        heard_problem(name, problem);
    }
}

void languages_report_to(void (*heard)(const char *name, const char *problem)) {
    heard_problem = heard;
}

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

static void add_language(const char *data, const char *name, const toml_datum_t *settings, bool recipe) {
    Language language = {.name = name, .settings = settings, .recipe = recipe};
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

// The languages keep pointing into the result, so it is never freed.
static toml_datum_t parse(char *text, size_t length) {
    toml_result_t result = toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);
    free(text);

    if (!result.ok) {
        report("languages.toml", result.errmsg);
    }

    return result.ok ? result.toptab : (toml_datum_t){0};
}

static const toml_datum_t *find(const toml_datum_t *table, const char *name) {
    for (int i = 0; table->type == TOML_TABLE && i < table->u.tab.size; i++) {
        if (strcmp(table->u.tab.key[i], name) == 0) {
            return &table->u.tab.value[i];
        }
    }

    return NULL;
}

static Language *language_named(const char *name) {
    for (size_t i = 0; i < language_count; i++) {
        if (strcmp(languages[i].name, name) == 0) {
            return &languages[i];
        }
    }

    return NULL;
}

static void add_listed(const char *data, toml_datum_t name) {
    toml_datum_t known = toml_get(recipes, "language");
    const toml_datum_t *settings = name.type == TOML_STRING ? find(&known, name.u.s) : NULL;

    if (settings && !language_named(name.u.s)) {
        add_language(data, name.u.s, settings, true);
        toml_datum_t needs = toml_get(*settings, "needs");

        for (int i = 0; needs.type == TOML_ARRAY && i < needs.u.arr.size; i++) {
            add_listed(data, needs.u.arr.elem[i]);
        }
    } else if (!settings && !(name.type == TOML_STRING && language_named(name.u.s))) {
        char problem[ERROR_LIMIT];
        snprintf(problem, sizeof problem, "Swan doesn't know the language “%.100s”.",
                 name.type == TOML_STRING ? name.u.s : "");
        report("languages.toml", problem);
    }
}

static void read_languages(void) {
    char *config = platform_config_folder();
    char *data = platform_data_folder();
    char *known = platform_resource("recipes");
    char *text;
    size_t length;
    char error[ERROR_LIMIT];

    if (config && data && read_file(config, "languages.toml", &text, &length, error)) {
        own = parse(text, length);

        if (known && read_file(known, "languages.toml", &text, &length, error)) {
            recipes = parse(text, length);
        }
    }

    toml_datum_t table = toml_get(own, "language");
    toml_datum_t list = toml_get(own, "languages");
    int count = table.type == TOML_TABLE ? table.u.tab.size : 0;
    int listed = list.type == TOML_ARRAY ? list.u.arr.size : 0;
    toml_datum_t known_table = toml_get(recipes, "language");
    int most = known_table.type == TOML_TABLE ? known_table.u.tab.size : 0;
    languages = allocate((size_t)(count + most) * sizeof *languages);

    for (int i = 0; i < count; i++) {
        add_language(data, table.u.tab.key[i], &table.u.tab.value[i], false);
    }

    for (int i = 0; i < listed; i++) {
        add_listed(data, list.u.arr.elem[i]);
    }

    free(config);
    free(data);
    free(known);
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

const char *language_id(const Language *language) {
    const char *id = text_in(*language->settings, "id");

    return id ? id : language->name;
}

static toml_datum_t server_named(const char *name) {
    toml_datum_t settings = name ? toml_get(toml_get(own, "server"), name) : (toml_datum_t){0};

    return settings.type == TOML_TABLE || !name ? settings : toml_get(toml_get(recipes, "server"), name);
}

static toml_datum_t server_settings(const Language *language) {
    return server_named(text_in(*language->settings, "server"));
}

const char *language_server_program(const Language *language) {
    return text_at(toml_get(server_settings(language), "run"), 0);
}

const char *language_server(const Language *language) {
    bool given = language_server_program(language) || toml_get(server_settings(language), "download").type == TOML_TABLE;

    return given ? text_in(*language->settings, "server") : NULL;
}

const char *language_server_argument(const Language *language, int index) {
    toml_datum_t settings = server_settings(language);

    return language_server_program(language) ? text_at(toml_get(settings, "run"), index + 1)
                                             : text_at(toml_get(settings, "arguments"), index);
}

bool is_checksum(const char *text) {
    size_t length = strlen(text);

    return (length == 64 || length == 128) && strspn(text, "0123456789abcdefABCDEF") == length;
}

static bool find_source(const char *name, ServerSource *source) {
    static const struct {
        const char *key;
        DownloadKind kind;
    } kinds[] = {
        {"url", DOWNLOAD_FIXED},
        {"github", DOWNLOAD_GITHUB},
        {"npm", DOWNLOAD_NPM},
        {"extension", DOWNLOAD_EXTENSION},
        {"go", DOWNLOAD_GO},
    };

    if (!name) {
        return false;
    }

    toml_datum_t server = server_named(name);
    toml_datum_t download = toml_get(server, "download");
    toml_datum_t here = toml_get(download, platform_name());
    download = here.type == TOML_TABLE ? here : download;
    toml_datum_t node = toml_get(download, "node");
    *source = (ServerSource){.name = name,
                             .file = text_in(download, "file"),
                             .version = text_in(server, "version"),
                             .checksum = text_in(download, "sha256"),
                             .program = text_in(download, "program"),
                             .needs_node = node.type == TOML_BOOLEAN && node.u.boolean};
    source->program = source->program ? source->program : name;

    for (size_t i = 0; i < sizeof kinds / sizeof *kinds && !source->place; i++) {
        source->kind = kinds[i].kind;
        source->place = text_in(download, kinds[i].key);
    }

    bool fixed = source->version && source->checksum && is_checksum(source->checksum);

    return source->place && (source->kind != DOWNLOAD_FIXED || fixed) &&
           (source->kind != DOWNLOAD_GITHUB || source->file);
}

bool language_server_source(const Language *language, ServerSource *source) {
    return find_source(language_server(language), source);
}

bool language_server_need(const Language *language, int index, ServerSource *source) {
    return find_source(text_at(toml_get(server_settings(language), "needs"), index), source);
}

const toml_datum_t *language_server_options(const Language *language) {
    toml_datum_t settings = server_settings(language);

    return find(&settings, "options");
}

bool language_server_wants_snippets(const Language *language) {
    toml_datum_t snippets = toml_get(server_settings(language), "snippets");

    return snippets.type == TOML_BOOLEAN && snippets.u.boolean;
}

const char *language_for_clang(const Language *language) {
    return strcmp(language->name, "c") == 0 ? "c" : strcmp(language->name, "objc") == 0 ? "objective-c" : NULL;
}

const char *clang_setting(const char *key, int index) {
    return text_at(toml_get(toml_get(recipes, "clang"), key), index);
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
                // Nearly all C is also Objective-C, but not the other way around.
                Language *objc = strcmp(all[i].name, "c") == 0 && matches("*.h", path) ? language_named("objc") : NULL;

                return objc ? objc : &all[i];
            }
        }
    }

    return NULL;
}

static char *next_word(char **rest) {
    char *word = *rest + strspn(*rest, " \t");
    char *end = word + strcspn(word, " \t\r\n");
    *rest = *end ? end + 1 : end;
    *end = 0;

    return word;
}

static char *without_folder(char *path) {
    char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

static char *program_in(char *line) {
    char *rest = line + strlen("#!");
    char *program = without_folder(next_word(&rest));

    if (strcmp(program, "env") == 0) {
        char *word;

        do {
            word = next_word(&rest);
        } while (*word == '-' || strchr(word, '='));

        program = without_folder(word);
    }

    size_t length = strlen(program);

    // The version, as in python3.12.
    while (length > 0 && strchr("0123456789.", program[length - 1])) {
        program[--length] = 0;
    }

    return program;
}

Language *language_of(const char *path, const Buffer *text) {
    Language *language = language_for(path);
    char line[256];
    line[buffer_read(text, 0, sizeof line - 1, line)] = 0;

    if (language || strncmp(line, "#!", 2) != 0) {
        return language;
    }

    line[strcspn(line, "\n")] = 0;
    const char *program = program_in(line);
    size_t count;
    Language *all = languages_all(&count);

    for (size_t i = 0; i < count; i++) {
        if (language_has(&all[i], "interpreters", program)) {
            return &all[i];
        }
    }

    return NULL;
}

Language *language_called(const char *name) {
    Language *language = language_named(name);

    if (language) {
        return language;
    }

    char *path = join("a", ".", name);
    language = language_for(path);
    free(path);

    return language;
}

void language_report(const Language *language, const char *problem) {
    report(language->name, problem);
}

const struct TSLanguage *language_load_grammar(const Language *language, char problem[ERROR_LIMIT]) {
    char *path = path_join(language->folder, PARSER_FILE);
    char *function = join("tree_sitter", "_", language->name);
    PlatformFunction found = platform_load(path, function, problem);
    const struct TSLanguage *grammar = found ? ((const struct TSLanguage *(*)(void))found)() : NULL;
    free(path);
    free(function);

    if (found && !grammar) {
        snprintf(problem, ERROR_LIMIT, "The grammar is empty.");
    }

    return grammar;
}

static char *rules_in(char *folder, const char *name, size_t *length) {
    char *queries = folder ? join(folder, "/queries/", name) : NULL;
    char *rules = NULL;
    char error[ERROR_LIMIT];

    if (queries && !read_file(queries, RULES_FILE, &rules, length, error)) {
        rules = NULL;
    }

    free(folder);
    free(queries);

    return rules;
}

char *language_read_rules(const Language *language, size_t *length, char problem[ERROR_LIMIT]) {
    char error[ERROR_LIMIT];
    char *rules = rules_in(platform_config_folder(), language->name, length);

    // Swan's rules only fit the grammar that Swan chose.
    if (!rules && language->recipe) {
        rules = rules_in(platform_resource("recipes"), language->name, length);
    }

    if (!rules && !read_file(language->folder, RULES_FILE, &rules, length, error)) {
        snprintf(problem, ERROR_LIMIT, "It has no " RULES_FILE ".");
        return NULL;
    }

    return rules;
}
