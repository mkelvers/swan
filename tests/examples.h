#pragma once

#include "platform/platform.h"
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

static inline void link_folder(const char *folder, const char *home, const char *place) {
    char target[PATH_MAX];
    char path[PATH_MAX];
    CHECK(realpath(folder, target));
    snprintf(path, sizeof path, "%s/%s", home, place);
    *strrchr(path, '/') = 0;
    CHECK(platform_make_folder(path));
    snprintf(path, sizeof path, "%s/%s", home, place);

    char linked[PATH_MAX];

    // An older build may have linked to another folder.
    if (!realpath(path, linked) || strcmp(linked, target) != 0) {
        unlink(path);
    }

    CHECK(symlink(target, path) == 0 || access(path, F_OK) == 0);
}

// Moves to another home folder, with the languages of this repository.
static inline void use_languages(const char *home) {
    mkdir("build/languages", 0700);
    link_folder("resources/languages", home, ".swan");
    link_folder("build/languages", home, "Library/Application Support/Swan/Languages");
    CHECK(setenv("HOME", home, 1) == 0);
}

// Moves to another home folder, with only the language whose server comes with the developer tools.
static inline void use_c(const char *home) {
    char path[PATH_MAX];
    mkdir("build/languages", 0700);
    link_folder("build/languages", home, "Library/Application Support/Swan/Languages");
    snprintf(path, sizeof path, "%s/.swan", home);
    CHECK(platform_make_folder(path));
    snprintf(path, sizeof path, "%s/.swan/languages.toml", home);
    FILE *file = fopen(path, "w");
    CHECK(file && fputs("languages = [\"c\"]\n", file) >= 0 && fclose(file) == 0);
    CHECK(setenv("HOME", home, 1) == 0);
}

static inline glob_t find_samples(void) {
    glob_t queries;
    glob_t samples;
    CHECK(glob("resources/languages/queries/*", 0, NULL, &queries) == 0);
    CHECK(glob("tests/languages/*/sample.*", 0, NULL, &samples) == 0);

    // No file is only markdown_inline, so the examples for Markdown have it.
    CHECK(samples.gl_pathc + 1 == queries.gl_pathc);
    globfree(&queries);

    return samples;
}

// Every tests/languages/<name>/examples.txt has pairs of lines under each heading. The path is that of the sample.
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
