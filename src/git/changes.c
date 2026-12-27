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
typedef struct {
    const char **items;
    char **owned;
    size_t count;
    size_t owned_count;
} Arguments;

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

static void add_setting(Arguments *arguments, const char *name, const char *value) {
    size_t size = strlen(name) + strlen(value) + 2;
    char *setting = allocate(size);
    snprintf(setting, size, "%s=%s", name, value);
    arguments->items[arguments->count++] = "-c";
    arguments->items[arguments->count++] = setting;
    arguments->owned[arguments->owned_count++] = setting;
}

static bool ends_with(const char *text, const char *end) {
    size_t length = strlen(text);
    size_t end_length = strlen(end);

    return length >= end_length && strcmp(text + length - end_length, end) == 0;
}

// To compare a file, Git can run a program over it first. One from the user's own settings, such as Git LFS, is fine.
// One that the repository chose isn't, because a folder could then run anything as soon as it is opened. Returns false
// if such a program can't be turned off.
static bool leave_out_filters(const char *folder, Arguments *arguments) {
    static const char pattern[] = "^filter\\..*\\.(clean|process|required)$";
    const char *const question[] = {"config", "-z", "--show-scope", "--name-only", "--get-regexp", pattern, NULL};
    char *output;
    size_t length;
    int result = git_ask(folder, question, "", 0, &output, &length);
    size_t count = 0;

    for (size_t i = 0; i < length; i++) {
        count += !output[i];
    }

    arguments->items = allocate((count + 16) * sizeof *arguments->items);
    arguments->owned = allocate(count * sizeof *arguments->owned);
    // It is 1 when there are none.
    bool safe = result == 0 || result == 1;

    for (const char *scope = output, *end = output + length; safe && scope < end;) {
        const char *name = scope + strlen(scope) + 1;

        if (name >= end) {
            safe = false;
            break;
        }

        if (strcmp(scope, "local") == 0 || strcmp(scope, "worktree") == 0) {
            // Git would take what comes before the first one as the name.
            safe = !strchr(name, '=');
            add_setting(arguments, name, ends_with(name, ".required") ? "false" : "");
        }

        scope = name + strlen(name) + 1;
    }

    free(output);

    return safe;
}

static bool ask_status(const char *folder, char **output, size_t *length) {
    // Looking into a submodule would use the settings of that one. Each has rows of its own, which are asked about there.
    static const char *const status[] = {"status", "--porcelain=v2", "-z", "--untracked-files=all", "--no-renames",
                                         "--ignore-submodules=dirty", "--", ".", NULL};
    Arguments arguments = {0};
    bool safe = leave_out_filters(folder, &arguments);
    *output = NULL;
    *length = 0;

    if (safe) {
        memcpy(arguments.items + arguments.count, status, sizeof status);
        safe = git_ask(folder, arguments.items, "", 0, output, length) == 0;
    }

    for (size_t i = 0; i < arguments.owned_count; i++) {
        free(arguments.owned[i]);
    }

    free(arguments.items);
    free(arguments.owned);

    return safe;
}

GitChanges *changes_find(const char *folder) {
    // The paths begin at the top of the repository.
    char *prefix = git_line(folder, (const char *const[]){"rev-parse", "--show-prefix", NULL});
    char *output = NULL;
    size_t length;

    if (!prefix || !ask_status(folder, &output, &length)) {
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
