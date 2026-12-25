#include "platform.h"
#include "text/allocate.h"

#include <dirent.h>
#include <dlfcn.h>
#include <limits.h>
#include <string.h>

const char *platform_language_folder(void) {
    static char folder[PATH_MAX];
    const char *home = getenv("HOME");
    snprintf(folder, sizeof folder, "%s/.swan/languages", home ? home : "");

    return home ? folder : NULL;
}

char **platform_list(const char *folder, size_t *count) {
    DIR *entries = opendir(folder);
    size_t capacity = 0;
    char **names = NULL;
    *count = 0;

    for (struct dirent *entry; entries && (entry = readdir(entries));) {
        if (entry->d_name[0] == '.') {
            continue;
        }

        if (*count == capacity) {
            capacity = capacity ? capacity * 2 : 16;
            names = reallocate(names, capacity * sizeof *names);
        }

        size_t size = strlen(entry->d_name) + 1;
        names[(*count)++] = memcpy(allocate(size), entry->d_name, size);
    }

    if (entries) {
        closedir(entries);
    }

    return names;
}

PlatformFunction platform_load(const char *path, const char *function, char error[ERROR_LIMIT]) {
    char file[PATH_MAX];
    snprintf(file, sizeof file, "%s.dylib", path);
    void *library = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    PlatformFunction found = library ? (PlatformFunction)dlsym(library, function) : NULL;

    if (!found) {
        const char *reason = dlerror();
        snprintf(error, ERROR_LIMIT, "%s", reason ? reason : "The function is missing.");
    }

    return found;
}
