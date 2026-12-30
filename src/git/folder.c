#include "folder.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

typedef struct {
    char *path;
    uint64_t sum;
} Known;

static struct {
    Known *folders;
    size_t count;
} known;

static uint64_t add_bytes(uint64_t sum, const void *bytes, size_t length) {
    for (size_t i = 0; i < length; i++) {
        sum = (sum ^ ((const unsigned char *)bytes)[i]) * 0x100000001B3;
    }

    return sum;
}

static uint64_t sum_of(const char *name, FileStamp stamp) {
    const int64_t parts[] = {stamp.file, stamp.size, stamp.modified};

    return add_bytes(add_bytes(0xCBF29CE484222325, name, strlen(name)), parts, sizeof parts);
}

// Returns false if there is no split index.
static bool sum_folder(const char *folder, uint64_t *sum) {
    static const char shared[] = "sharedindex.";
    FolderEntry *entries;
    size_t count;
    char error[ERROR_LIMIT];
    bool split = false;

    if (!platform_list(folder, &entries, &count, error)) {
        return false;
    }

    for (size_t i = 0; i < count; i++) {
        split |= strncmp(entries[i].name, shared, strlen(shared)) == 0;
    }

    // Git makes a lock for most changes, which leaves the folder with a new time even when it is gone again.
    *sum = split ? sum_of("", platform_stamp(folder)) : 0;

    for (size_t i = 0; i < count; i++) {
        if (split && strncmp(entries[i].name, shared, strlen(shared)) != 0) {
            size_t size = strlen(folder) + strlen(entries[i].name) + 2;
            char *path = allocate(size);
            snprintf(path, size, "%s/%s", folder, entries[i].name);
            // The entries come in any order.
            *sum += sum_of(entries[i].name, platform_stamp(path));
            free(path);
        }

        free(entries[i].name);
    }

    free(entries);

    return split;
}

bool git_folder_differs(const char *folder) {
    uint64_t sum;

    if (!sum_folder(folder, &sum)) {
        return true;
    }

    for (size_t i = 0; i < known.count; i++) {
        if (strcmp(known.folders[i].path, folder) == 0) {
            bool differs = known.folders[i].sum != sum;
            known.folders[i].sum = sum;

            return differs;
        }
    }

    known.folders = reallocate(known.folders, (known.count + 1) * sizeof *known.folders);
    known.folders[known.count++] = (Known){duplicate(folder), sum};

    return true;
}

void git_folders_forget(void) {
    for (size_t i = 0; i < known.count; i++) {
        free(known.folders[i].path);
    }

    free(known.folders);
    memset(&known, 0, sizeof known);
}
