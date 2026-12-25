#pragma once

#include "test.h"

#include <glob.h>
#include <limits.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    const char *first;
    const char *second;
} Example;

// Moves to another home folder, with the languages that the build made.
static inline void use_languages(const char *home) {
    char languages[PATH_MAX];
    char path[PATH_MAX];
    CHECK(realpath("build/languages", languages));
    mkdir(home, 0700);
    snprintf(path, sizeof path, "%s/.swan", home);
    mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/.swan/languages", home);
    CHECK(symlink(languages, path) == 0 || access(path, F_OK) == 0);
    CHECK(setenv("HOME", home, 1) == 0);
}

static inline glob_t find_samples(void) {
    glob_t folders;
    glob_t samples;
    CHECK(glob("languages/*/language.toml", 0, NULL, &folders) == 0);
    CHECK(glob("languages/*/sample.*", 0, NULL, &samples) == 0 && samples.gl_pathc == folders.gl_pathc);
    globfree(&folders);

    return samples;
}

// Every languages/<name>/examples.txt has pairs of lines under each heading. The path is that of the sample.
static inline void for_each_language(const char *heading, void (*test)(const char *path, const Example *, size_t)) {
    glob_t samples = find_samples();

    for (size_t i = 0; i < samples.gl_pathc; i++) {
        const char *sample = samples.gl_pathv[i];
        char path[256];
        snprintf(path, sizeof path, "%.*s/examples.txt", (int)(strrchr(sample, '/') - sample), sample);
        size_t length;
        char *text = read_file(path, &length);
        char *rest = text;
        Example examples[100];
        const char *first = NULL;
        size_t count = 0;
        bool found = false;

        for (char *line; (line = strsep(&rest, "\n"));) {
            if (strncmp(line, "== ", 3) == 0) {
                // An empty line may come before the next heading.
                CHECK(!first || !*first);
                first = NULL;
                found = strcmp(line + 3, heading) == 0;
            } else if (found && first) {
                CHECK(count < sizeof examples / sizeof *examples);
                examples[count++] = (Example){first, line};
                first = NULL;
            } else if (found) {
                first = line;
            }
        }

        if (count == 0) {
            fprintf(stderr, "%s has no examples under \"%s\"\n", path, heading);
            abort();
        }

        test(sample, examples, count);
        free(text);
    }

    globfree(&samples);
}
