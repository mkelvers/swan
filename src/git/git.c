#include "git.h"

#include "editor/text/allocate.h"

typedef struct {
    const char **items;
    char **owned;
    size_t count;
    size_t owned_count;
} Arguments;

static char *setting_of(const char *name, const char *value) {
    size_t size = strlen(name) + strlen(value) + 2;
    char *setting = allocate(size);
    snprintf(setting, size, "%s=%s", name, value);

    return setting;
}

static int ask(const char *folder, const char *index, const char *const *arguments, const char *input, size_t length,
               char **output, size_t *output_length) {
    char *setting = index ? setting_of("GIT_INDEX_FILE", index) : NULL;
    // Without the locks, it can't get in the way of a Git that someone else runs at the same time.
    // To make the index sparse, it would add objects to the repository even when it only reads.
    const char *const whole[] = {"env", setting, "git", "-c", "core.fsmonitor=false", "-c", "index.sparse=false",
                                 "--no-optional-locks", "-C", folder};
    const char *const *start = index ? whole : whole + 2;
    size_t used = sizeof whole / sizeof *whole - (size_t)(start - whole);
    size_t count = 0;

    while (arguments[count]) {
        count++;
    }

    const char **all = allocate((used + count + 1) * sizeof *all);
    memcpy(all, start, used * sizeof *all);
    memcpy(all + used, arguments, (count + 1) * sizeof *all);
    int result = platform_filter(all, input, length, output, output_length);
    free(all);
    free(setting);

    return result;
}

int git_ask(const char *folder, const char *const *arguments, const char *input, size_t length, char **output,
            size_t *output_length) {
    return ask(folder, NULL, arguments, input, length, output, output_length);
}

char *git_line(const char *folder, const char *const *arguments) {
    char *output;
    size_t length;

    if (git_ask(folder, arguments, "", 0, &output, &length) != 0) {
        free(output);
        return NULL;
    }

    if (length > 0 && output[length - 1] == '\n') {
        output[length - 1] = 0;
    }

    return output;
}

static void add_setting(Arguments *arguments, const char *name, const char *value) {
    char *setting = setting_of(name, value);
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

    arguments->items = allocate((count + 1) * sizeof *arguments->items);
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

int git_ask_unfiltered(const char *folder, const char *index, const char *const *arguments, char **output,
                       size_t *length) {
    Arguments all = {0};
    int result = -1;
    *output = NULL;
    *length = 0;

    if (leave_out_filters(folder, &all)) {
        size_t count = 0;

        while (arguments[count]) {
            count++;
        }

        all.items = reallocate(all.items, (all.count + count + 1) * sizeof *all.items);
        memcpy(all.items + all.count, arguments, (count + 1) * sizeof *all.items);
        result = ask(folder, index, all.items, "", 0, output, length);
    }

    for (size_t i = 0; i < all.owned_count; i++) {
        free(all.owned[i]);
    }

    free(all.items);
    free(all.owned);

    return result;
}
