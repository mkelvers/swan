#include "ignored.h"

#include "editor/text/allocate.h"

#include <stdlib.h>
#include <string.h>

static int by_text(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static char *whole_path(const char *folder, const char *inside) {
    size_t length = strlen(folder);
    size_t size = length + strlen(inside) + sizeof "/";
    char *path = allocate(size);
    bool slash = length > 0 && folder[length - 1] == '/';
    int written = snprintf(path, size, "%s%s%s", folder, slash ? "" : "/", inside);

    // Git marks a folder with one.
    if (path[written - 1] == '/') {
        path[written - 1] = 0;
    }

    char *composed = platform_compose(path);
    free(path);

    return composed;
}

static bool is_ignored_itself(const GitPlace *place) {
    const char *const arguments[] = {"check-ignore", "-q", "--no-index", "--", place->folder, NULL};
    char *output;
    size_t length;

    if (!*place->prefix) {
        return false;
    }

    bool ignored = git_ask_index(place, NULL, arguments, "", 0, &output, &length) == 0;
    free(output);

    return ignored;
}

static void add_from(IgnoredPaths *ignored, const GitPlace *place) {
    const char *const arguments[] = {"ls-files", "-z", "--others", "--ignored", "--exclude-standard", "--directory",
                                     NULL};
    char *output;
    size_t length;
    bool answered = git_ask_index(place, NULL, arguments, "", 0, &output, &length) == 0;
    size_t count = 0;

    for (const char *next = output; answered && next < output + length; next += strlen(next) + 1) {
        // A .gitignore in the folder can ignore all of it.
        answered = strcmp(next, "./") != 0;
        count++;
    }

    count = answered ? count : 0;

    ignored->paths = reallocate(ignored->paths, (ignored->count + count) * sizeof *ignored->paths);

    for (const char *next = output; count > 0; count--, next += strlen(next) + 1) {
        ignored->paths[ignored->count++] = whole_path(place->folder, next);
    }

    free(output);
    qsort(ignored->paths, ignored->count, sizeof *ignored->paths, by_text);
}

void ignored_add(IgnoredPaths *ignored, const char *folder) {
    GitPlace place;

    if (!platform_has_program("git") || !git_open(folder, &place)) {
        return;
    }

    if (!is_ignored_itself(&place)) {
        add_from(ignored, &place);
    }

    git_close(&place);
}

bool ignored_holds(const IgnoredPaths *ignored, const char *path) {
    if (ignored->count == 0) {
        return false;
    }

    char *part = platform_compose(path);
    bool found = false;

    for (char *end = part + strlen(part); end && !found; end = strrchr(part, '/')) {
        *end = 0;
        found = bsearch(&part, ignored->paths, ignored->count, sizeof *ignored->paths, by_text);
    }

    free(part);

    return found;
}

void ignored_free(IgnoredPaths *ignored) {
    for (size_t i = 0; i < ignored->count; i++) {
        free(ignored->paths[i]);
    }

    free(ignored->paths);
    *ignored = (IgnoredPaths){0};
}
