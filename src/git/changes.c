#include "changes.h"

#include "editor/text/allocate.h"
#include "git.h"

typedef struct {
    char *path;
    GitState state;
} Entry;
struct GitChanges {
    Entry *entries; // In the order of strcmp.
    size_t count;
    size_t capacity;
};
static const char *skip_fields(const char *text, const char *end, int count) {
    for (; count > 0 && text; count--) {
        text = memchr(text, ' ', (size_t)(end - text));
        text = text ? text + 1 : NULL;
    }

    return text;
}

static void add_entry(GitChanges *changes, const char *path, GitState state) {
    if (changes->count == changes->capacity) {
        changes->capacity = changes->capacity * 2 + 64;
        changes->entries = reallocate(changes->entries, changes->capacity * sizeof *changes->entries);
    }

    changes->entries[changes->count++] = (Entry){platform_compose(path), state};
}

// One entry of the second porcelain format. Returns NULL for something else, and otherwise its path.
static const char *read_entry(const char *entry, const char *end, GitState *state) {
    switch (*entry) {
    case '?':
        *state = GIT_NEW;
        return skip_fields(entry, end, 1);
    case 'u':
        *state = GIT_CONFLICT;
        return skip_fields(entry, end, 10);
    case '1':
        if (end - entry < 4) {
            return NULL;
        }

        // It was added and deleted again, so the last commit doesn't have it either.
        if (entry[2] == 'A' && entry[3] == 'D') {
            return NULL;
        }

        *state = entry[2] == 'A' || entry[3] == 'A' ? GIT_NEW : GIT_CHANGED;
        return skip_fields(entry, end, 8);
    default:
        return NULL;
    }
}

static int by_path(const void *a, const void *b) {
    const Entry *x = a;
    const Entry *y = b;

    return strcmp(x->path, y->path);
}

GitChanges *changes_find(const char *folder) {
    // Looking into a submodule would use the settings of that one. Each has rows of its own, which are asked about
    // there.
    static const char *const status[] = {"status", "--porcelain=v2", "-z", "--untracked-files=all", "--no-renames",
                                         "--ignore-submodules=dirty", "--", ".", NULL};
    // The paths begin at the top of the repository.
    char *prefix = git_line(folder, (const char *const[]){"rev-parse", "--show-prefix", NULL});
    char *output = NULL;
    size_t length;

    if (!prefix || git_ask_unfiltered(folder, NULL, status, &output, &length) != 0) {
        free(prefix);
        free(output);
        return NULL;
    }

    GitChanges *changes = allocate(sizeof *changes);
    *changes = (GitChanges){0};
    size_t prefix_length = strlen(prefix);

    for (const char *entry = output; entry < output + length;) {
        const char *end = entry + strlen(entry);
        GitState state;
        const char *path = read_entry(entry, end, &state);

        if (path && strncmp(path, prefix, prefix_length) == 0) {
            add_entry(changes, path + prefix_length, state);
        }

        entry = end + 1;
    }

    if (changes->count > 0) {
        qsort(changes->entries, changes->count, sizeof *changes->entries, by_path);
    }

    free(prefix);
    free(output);

    return changes;
}

void changes_free(GitChanges *changes) {
    if (!changes) {
        return;
    }

    for (size_t i = 0; i < changes->count; i++) {
        free(changes->entries[i].path);
    }

    free(changes->entries);
    free(changes);
}

static size_t first_from(const GitChanges *changes, const char *path) {
    size_t low = 0;
    size_t high = changes->count;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (strcmp(changes->entries[middle].path, path) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

GitState changes_state(const GitChanges *changes, const char *path) {
    char *own = platform_compose(path);
    size_t length = strlen(own);
    GitState state = GIT_SAME;

    // A file that is no longer in Git but still there has two entries.
    for (size_t i = first_from(changes, own); i < changes->count && strcmp(changes->entries[i].path, own) == 0; i++) {
        state = changes->entries[i].state > state ? changes->entries[i].state : state;
    }

    // Names such as “a-b” come between “a” and “a/b”.
    own = reallocate(own, length + 2);
    memcpy(own + length, "/", 2);

    for (size_t i = first_from(changes, own);
         i < changes->count && state < GIT_CONFLICT && strncmp(changes->entries[i].path, own, length + 1) == 0; i++) {
        state = changes->entries[i].state > state ? changes->entries[i].state : state;
    }

    free(own);

    return state;
}
