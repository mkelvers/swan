#include "files.h"

#include "platform/platform.h"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>
#include <uuid/uuid.h>

static const char *recovery_folder(void) {
    static char folder[PATH_MAX];
    char *data = folder[0] ? NULL : platform_data_folder();

    if (data) {
        snprintf(folder, sizeof folder, "%s/Recovery", data);
        free(data);

        if (!platform_make_folder(folder)) {
            folder[0] = 0;
        }
    }

    return folder[0] ? folder : NULL;
}

static bool take_lock(const char *lock_path) {
    int file = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);

    if (file < 0) {
        return false;
    }

    if (flock(file, LOCK_EX | LOCK_NB) != 0) {
        close(file);
        return false;
    }

    return true;
}

const char *platform_recovery_path(void) {
    static char path[PATH_MAX];
    const char *folder = recovery_folder();

    if (path[0] || !folder) {
        return path[0] ? path : NULL;
    }

    uuid_t id;
    uuid_string_t name;
    uuid_generate(id);
    uuid_unparse_lower(id, name);
    char lock[PATH_MAX];
    snprintf(lock, sizeof lock, "%s/%s.lock", folder, name);

    if (!take_lock(lock)) {
        return NULL;
    }

    snprintf(path, sizeof path, "%s/%s.txt", folder, name);

    return path;
}

char *platform_recovery_orphan(void) {
    const char *own = platform_recovery_path();
    const char *folder = recovery_folder();
    DIR *entries = folder ? opendir(folder) : NULL;
    char *orphan = NULL;

    if (!entries) {
        return NULL;
    }

    for (struct dirent *entry; !orphan && (entry = readdir(entries));) {
        const char *extension = strrchr(entry->d_name, '.');

        if (!extension || strcmp(extension, ".lock") != 0) {
            continue;
        }

        char lock[PATH_MAX];
        char path[PATH_MAX];
        int stem = (int)(extension - entry->d_name);
        snprintf(lock, sizeof lock, "%s/%s", folder, entry->d_name);
        snprintf(path, sizeof path, "%s/%.*s.txt", folder, stem, entry->d_name);

        if ((own && strcmp(path, own) == 0) || !take_lock(lock)) {
            continue;
        }

        char unfinished[PATH_MAX];
        snprintf(unfinished, sizeof unfinished, "%s" UNFINISHED, path);
        unlink(unfinished);

        if (access(path, F_OK) == 0) {
            orphan = strdup(path);
        } else {
            unlink(lock);
        }
    }

    closedir(entries);

    return orphan;
}
