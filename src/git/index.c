#include "index.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

static char *path_in(const char *folder, const char *name) {
    size_t size = strlen(folder) + strlen(name) + 2;
    char *path = allocate(size);
    snprintf(path, size, "%s/%s", folder, name);

    return path;
}

char *index_copy(const char *index) {
    char *folder = platform_temporary_folder();

    if (!folder) {
        return NULL;
    }

    char *copy = path_in(folder, "index");
    // Git only writes once it has made this itself.
    char *lock = path_in(folder, "index.lock");
    // Git knows by the time of the index which files could have changed right after it.
    bool made = platform_make_folder(lock) && (platform_stamp(index).file == 0 || platform_clone(index, copy));
    free(lock);
    free(folder);

    if (!made) {
        index_copy_delete(copy);
        return NULL;
    }

    return copy;
}

void index_copy_delete(char *copy) {
    if (copy) {
        *strrchr(copy, '/') = 0;
        platform_delete_folder(copy);
        free(copy);
    }
}
