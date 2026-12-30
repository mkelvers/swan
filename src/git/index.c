#include "index.h"

#include "editor/text/allocate.h"
#include "git.h"

static char *path_in(const char *folder, const char *name) {
    size_t size = strlen(folder) + strlen(name) + 2;
    char *path = allocate(size);
    snprintf(path, size, "%s/%s", folder, name);

    return path;
}

void index_copy_open(IndexCopy *copy) {
    // The system deletes temporary files that are old.
    if (!copy->folder || !platform_is_folder(copy->folder)) {
        index_copy_close(copy);
        copy->folder = platform_temporary_folder();
    }
}

// Where Git has the index of the folder, which a linked worktree and a submodule have elsewhere. NULL if it isn't in a
// repository.
static char *find_index(const char *folder) {
    char *found = git_line(folder, (const char *const[]){"rev-parse", "--git-path", "index", NULL});

    if (!found) {
        return NULL;
    }

    char *path = *found == '/' ? duplicate(found) : path_in(folder, found);
    // A copy of a link would still lead to the index, and Git would lock that.
    char *real = platform_resolve(path);
    free(found);

    if (!real) {
        return path;
    }

    free(path);

    return real;
}

static bool is_same(FileStamp a, FileStamp b) {
    return a.file == b.file && a.size == b.size && a.modified == b.modified;
}

char *index_copy_renew(IndexCopy *copy, const char *folder) {
    char *original = copy->folder ? find_index(folder) : NULL;

    if (!original) {
        return NULL;
    }

    char *path = path_in(copy->folder, "index");
    // Git replaces the index as a whole. If it does that after this, the copy is made again the next time.
    FileStamp stamp = platform_stamp(original);
    bool current = copy->original && strcmp(copy->original, original) == 0 && is_same(copy->stamp, stamp) &&
                   platform_stamp(path).file != 0;
    free(copy->original);
    copy->original = original;
    copy->stamp = stamp;

    if (current) {
        return path;
    }

    char error[ERROR_LIMIT];
    platform_delete(path);

    // It keeps the time of the index, by which Git knows the files that could have changed right after it.
    if (stamp.file != 0 && !platform_duplicate(original, path, error)) {
        free(path);
        return NULL;
    }

    return path;
}

void index_copy_close(IndexCopy *copy) {
    if (copy->folder) {
        platform_delete_folder(copy->folder);
    }

    free(copy->folder);
    free(copy->original);
    *copy = (IndexCopy){0};
}
