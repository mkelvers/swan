#include "languages.h"

#include "platform.h"
#include "text/allocate.h"

#include <string.h>

static Language *languages;
static size_t language_count;

static char *join(const char *first, const char *between, const char *second) {
    size_t size = strlen(first) + strlen(between) + strlen(second) + 1;
    char *joined = allocate(size);
    snprintf(joined, size, "%s%s%s", first, between, second);

    return joined;
}

static bool read_file(const char *folder, const char *name, char **text, size_t *length, char error[ERROR_LIMIT]) {
    FileStamp stamp;
    char *path = join(folder, "/", name);
    bool succeeded = platform_read(path, text, length, &stamp, error);
    free(path);

    return succeeded;
}

static int by_name(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// Only looks at the settings. A language is loaded when a file needs it.
static void find_languages(void) {
    const char *folder = platform_language_folder();
    size_t count = 0;
    char **names = folder ? platform_list(folder, &count) : NULL;
    languages = allocate(count * sizeof *languages);

    if (count > 0) {
        qsort(names, count, sizeof *names, by_name);
    }

    for (size_t i = 0; i < count; i++) {
        Language language = {.folder = join(folder, "/", names[i])};
        char error[ERROR_LIMIT];
        free(names[i]);

        if (!read_file(language.folder, "settings", &language.settings, &language.settings_length, error)) {
            free(language.folder);
            continue;
        }

        language.settings = reallocate(language.settings, language.settings_length + 1);
        language.settings[language.settings_length] = 0;

        for (size_t j = 0; j < language.settings_length; j++) {
            if (language.settings[j] == '\n' || language.settings[j] == '\r') {
                language.settings[j] = 0;
            }
        }

        languages[language_count++] = language;
    }

    free(names);
}

const char *language_setting(const Language *language, const char *name, const char *previous) {
    size_t length = strlen(name);
    const char *line = previous ? previous + strlen(previous) + 1 : language->settings;

    for (; line < language->settings + language->settings_length; line += strlen(line) + 1) {
        if (strncmp(line, name, length) == 0 && line[length] == ' ') {
            return line + length + 1;
        }
    }

    return NULL;
}

bool language_has(const Language *language, const char *name, const char *value) {
    const char *found = NULL;

    while ((found = language_setting(language, name, found))) {
        if (strcmp(found, value) == 0) {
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
    if (!languages) {
        find_languages();
    }

    const char *slash = strrchr(path, '/');

    for (size_t i = 0; i < language_count; i++) {
        const char *pattern = NULL;

        while ((pattern = language_setting(&languages[i], "files", pattern))) {
            if (matches(pattern, slash ? slash + 1 : path)) {
                return &languages[i];
            }
        }
    }

    return NULL;
}

void language_report(const Language *language, const char *problem) {
    fprintf(stderr, "swan: %s: %s\n", language->folder, problem);
}

const struct TSLanguage *language_load_grammar(const Language *language) {
    char error[ERROR_LIMIT] = "The grammar is empty.";
    char *path = join(language->folder, "/", "parser");
    char *function = join("tree_sitter", "_", strrchr(language->folder, '/') + 1);
    PlatformFunction found = platform_load(path, function, error);
    const struct TSLanguage *grammar = found ? ((const struct TSLanguage *(*)(void))found)() : NULL;
    free(path);
    free(function);

    if (!grammar) {
        language_report(language, error);
    }

    return grammar;
}

char *language_read_rules(const Language *language, size_t *length) {
    char *rules;
    char error[ERROR_LIMIT];

    if (!read_file(language->folder, "highlights.scm", &rules, length, error)) {
        char problem[ERROR_LIMIT + 32];
        snprintf(problem, sizeof problem, "highlights.scm: %s", error);
        language_report(language, problem);
        return NULL;
    }

    return rules;
}
