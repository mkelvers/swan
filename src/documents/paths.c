#include "paths.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"
#include "sides.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

char *real_place(const char *path) {
    char *folder = folder_of(path);
    char *real = strcmp(folder, path) == 0 ? duplicate(folder) : real_path(folder);
    char *place = path_in_folder(real, name_of(path));
    free(real);
    free(folder);

    return place;
}

char *real_path(const char *path) {
    char *real = platform_resolve(path);

    return real ? real : real_place(path);
}

bool are_together(const char *one, const char *other) {
    size_t length = (size_t)(name_of(one) - one);

    return (size_t)(name_of(other) - other) == length && strncmp(one, other, length) == 0;
}

bool would_be_same(const char *one, const char *other) {
    if (strcasecmp(name_of(one), name_of(other)) != 0) {
        return false;
    }

    char *real = real_path(one);
    char *real_other = real_path(other);
    bool same = strcasecmp(real, real_other) == 0;
    free(real);
    free(real_other);

    return same;
}

static int compare_paths(const void *one, const void *other) {
    return strcasecmp(*(char *const *)one, *(char *const *)other);
}

Paths find_paths(const char *const *list, size_t count) {
    Paths paths = {allocate(2 * count * sizeof *paths.list), 0};
    const char *last = NULL;
    char *real_folder = NULL;

    for (size_t i = 0; i < count; i++) {
        if (!list[i]) {
            continue;
        }

        if (!last || !are_together(last, list[i])) {
            char *folder = folder_of(list[i]);
            free(real_folder);
            real_folder = real_path(folder);
            free(folder);
        }

        last = list[i];
        paths.list[paths.count++] = duplicate(last);
        paths.list[paths.count++] = path_in_folder(real_folder, name_of(last));
    }

    free(real_folder);

    if (paths.count > 0) {
        qsort(paths.list, paths.count, sizeof *paths.list, compare_paths);
    }

    return paths;
}

static bool is_written_in(const Paths *paths, const char *path) {
    char *folder = duplicate(path);
    bool found = false;

    for (char *end = folder + strlen(folder); end && end > folder && !found; end = strrchr(folder, '/')) {
        *end = 0;
        found = bsearch(&folder, paths->list, paths->count, sizeof *paths->list, compare_paths);
    }

    free(folder);

    return found;
}

bool is_in_paths(const Paths *paths, const char *path) {
    char *real = real_path(path);
    bool found = is_written_in(paths, path) || is_written_in(paths, real);
    free(real);

    return found;
}

bool any_in_paths(const Paths *some, const Paths *paths) {
    for (size_t i = 0; paths->count > 0 && i < some->count; i++) {
        if (is_written_in(paths, some->list[i])) {
            return true;
        }
    }

    return false;
}

void release_paths(Paths *paths) {
    for (size_t i = 0; i < paths->count; i++) {
        free(paths->list[i]);
    }

    free(paths->list);
    *paths = (Paths){0};
}
