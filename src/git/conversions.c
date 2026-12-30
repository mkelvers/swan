#include "conversions.h"

#include "editor/text/allocate.h"
#include "git.h"

static const char *next_field(const char **next, const char *end) {
    const char *field = *next;

    if (field >= end) {
        return NULL;
    }

    *next += strlen(field) + 1;

    return field;
}

bool *find_conversions(const char *folder, const char *paths, size_t length, size_t count) {
    enum { ATTRIBUTES = 3 };
    const char *const question[] = {"check-attr", "-z", "--stdin", "filter", "ident", "working-tree-encoding", NULL};
    bool *converted = allocate(count * sizeof *converted);
    char *output;
    size_t output_length;
    bool found = git_ask_index(folder, NULL, question, paths, length, &output, &output_length) == 0;
    const char *next = output;
    const char *end = found ? output + output_length : output;

    for (size_t i = 0; i < count; i++) {
        converted[i] = false;

        for (size_t j = 0; j < ATTRIBUTES; j++) {
            next_field(&next, end); // The path.
            next_field(&next, end); // The attribute.
            const char *value = next_field(&next, end);
            // Without an answer, the text can't be trusted.
            converted[i] |= !value || (strcmp(value, "unspecified") != 0 && strcmp(value, "unset") != 0);
        }
    }

    free(output);

    return converted;
}
