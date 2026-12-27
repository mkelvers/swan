#include "git.h"

#include "editor/text/allocate.h"

int git_ask(const char *folder, const char *const *arguments, const char *input, size_t length, char **output,
            size_t *output_length) {
    // Without the locks, it can't get in the way of a Git that someone else runs at the same time.
    const char *const start[] = {"git", "-c", "core.fsmonitor=false", "--no-optional-locks", "-C", folder};
    size_t used = sizeof start / sizeof *start;
    size_t count = 0;

    while (arguments[count]) {
        count++;
    }

    const char **all = allocate((used + count + 1) * sizeof *all);
    memcpy(all, start, sizeof start);
    memcpy(all + used, arguments, (count + 1) * sizeof *all);
    int result = platform_filter(all, input, length, output, output_length);
    free(all);

    return result;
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
