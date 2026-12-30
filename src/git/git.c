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

static int run(const char *folder, const char *const *settings, size_t setting_count, const char *const *arguments,
               const char *input, size_t length, char **output, size_t *output_length) {
    // Without the locks, it can't get in the way of a Git that someone else runs at the same time.
    const char *const start[] = {"git", "-c", "core.fsmonitor=false", "--no-optional-locks", "-C", folder};
    size_t used = setting_count + sizeof start / sizeof *start;
    size_t count = 0;

    while (arguments[count]) {
        count++;
    }

    const char **all = allocate((used + count + 1) * sizeof *all);

    for (size_t i = 0; i < setting_count; i++) {
        all[i] = settings[i];
    }

    memcpy(all + setting_count, start, sizeof start);
    memcpy(all + used, arguments, (count + 1) * sizeof *all);
    int result = platform_filter(all, input, length, output, output_length);
    free(all);

    return result;
}

int git_ask(const char *folder, const char *const *arguments, const char *input, size_t length, char **output,
            size_t *output_length) {
    return run(folder, NULL, 0, arguments, input, length, output, output_length);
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

// Git repeats what it doesn't know. No path has two slashes in a row, but one can have line breaks.
#define END_OF_PATH "--//"

// Takes the path from the start of an answer.
static char *take_path(const char *folder, const char **answer) {
    const char *found = *answer;
    const char *end = strstr(found, "\n" END_OF_PATH "\n");

    if (!end) {
        return NULL;
    }

    size_t size = strlen(folder) + (size_t)(end - found) + 2;
    char *path = allocate(size);
    bool whole = *found == '/';
    snprintf(path, size, "%s%s%.*s", whole ? "" : folder, whole ? "" : "/", (int)(end - found), found);
    *answer = end + strlen("\n" END_OF_PATH "\n");

    return path;
}

bool git_open(const char *folder, GitPlace *place) {
    // Each command takes a while to start, so this asks for everything at once.
    char *answer = git_line(folder, (const char *const[]){"rev-parse", "--git-path", "objects", END_OF_PATH,
                                                          "--git-path", "index", END_OF_PATH, "--show-prefix", NULL});
    // A path can begin with “..”, which older ones would take from the folder that a link is in.
    char *real = platform_resolve(folder);
    const char *next = answer ? answer : "";
    *place = (GitPlace){.folder = folder};
    place->objects = take_path(real ? real : folder, &next);
    place->index = place->objects ? take_path(real ? real : folder, &next) : NULL;
    place->prefix = place->index ? duplicate(next) : NULL;
    free(real);
    free(answer);

    if (!place->prefix) {
        git_close(place);
        return false;
    }

    return true;
}

void git_close(GitPlace *place) {
    free(place->objects);
    free(place->index);
    free(place->prefix);
    *place = (GitPlace){0};
}

// The path is one of a list, so it has to be in quotes.
static char *setting_of_objects(const char *path) {
    static const char name[] = "GIT_ALTERNATE_OBJECT_DIRECTORIES=\"";
    char *setting = allocate(sizeof name + 2 * strlen(path) + 1);
    size_t length = sizeof name - 1;
    memcpy(setting, name, length);

    for (; *path; path++) {
        if (*path == '"' || *path == '\\') {
            setting[length++] = '\\';
        }

        setting[length++] = *path;
    }

    memcpy(setting + length, "\"", 2);

    return setting;
}

int git_ask_index(const GitPlace *place, const char *copy, const char *const *arguments, const char *input,
                  size_t length, char **output, size_t *output_length) {
    // It finds the objects that are there, but has no place for others.
    char *added = setting_of("GIT_OBJECT_DIRECTORY", platform_empty_folder());
    char *found = setting_of_objects(place->objects);
    char *index = copy ? setting_of("GIT_INDEX_FILE", copy) : NULL;
    const char *const settings[] = {added, found, index};
    int result = run(place->folder, settings, copy ? 3 : 2, arguments, input, length, output, output_length);
    free(added);
    free(found);
    free(index);

    return result;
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

int git_ask_unfiltered(const GitPlace *place, const char *copy, const char *const *arguments, char **output,
                       size_t *length) {
    Arguments all = {0};
    int result = -1;
    *output = NULL;
    *length = 0;

    if (leave_out_filters(place->folder, &all)) {
        size_t count = 0;

        while (arguments[count]) {
            count++;
        }

        all.items = reallocate(all.items, (all.count + count + 1) * sizeof *all.items);
        memcpy(all.items + all.count, arguments, (count + 1) * sizeof *all.items);
        result = git_ask_index(place, copy, all.items, "", 0, output, length);
    }

    for (size_t i = 0; i < all.owned_count; i++) {
        free(all.owned[i]);
    }

    free(all.items);
    free(all.owned);

    return result;
}
