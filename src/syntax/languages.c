#include "languages.h"

#include <stddef.h>
#include <string.h>

#include "language_list.h"

const char *language_setting(const Language *language, const char *name, const char *previous) {
    size_t length = strlen(name);
    const char *line = previous ? previous + strlen(previous) + 1 : language->settings;

    for (; *line; line += strlen(line) + 1) {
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
    const char *slash = strrchr(path, '/');

    for (size_t i = 0; i < sizeof languages / sizeof *languages; i++) {
        const char *pattern = NULL;

        while ((pattern = language_setting(&languages[i], "files", pattern))) {
            if (matches(pattern, slash ? slash + 1 : path)) {
                return &languages[i];
            }
        }
    }

    return NULL;
}
