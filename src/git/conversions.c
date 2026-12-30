#include "conversions.h"

#include "editor/text/allocate.h"

enum { FILTER, IDENT, ENCODING, TEXT, OLD_TEXT, EOL, ATTRIBUTES };

static const char *next_field(const char **next, const char *end) {
    const char *field = *next;

    if (field >= end) {
        return NULL;
    }

    *next += strlen(field) + 1;

    return field;
}

static bool is_set(const char *value) {
    return strcmp(value, "unspecified") != 0 && strcmp(value, "unset") != 0;
}

// Returns false if the attribute doesn't tell.
static bool read_text_attribute(const char *value, Endings *endings) {
    if (strcmp(value, "unset") == 0) {
        *endings = ENDINGS_KEPT;
    } else if (strcmp(value, "auto") == 0) {
        *endings = ENDINGS_GUESSED;
    } else if (strcmp(value, "set") == 0 || strcmp(value, "input") == 0) {
        *endings = ENDINGS_CONVERTED;
    } else {
        return false;
    }

    return true;
}

static bool read_attributes(const char *const *values, Endings *endings) {
    if (read_text_attribute(values[TEXT], endings) || read_text_attribute(values[OLD_TEXT], endings)) {
        return true;
    }

    // This one says that the file is text, unless another one said something about that.
    *endings = ENDINGS_CONVERTED;

    return strcmp(values[EOL], "lf") == 0 || strcmp(values[EOL], "crlf") == 0;
}

// For files without attributes.
static Endings usual_endings(const char *folder) {
    const char *const question[] = {"config", "--type=bool", "--get", "core.autocrlf", NULL};
    char *output;
    size_t length;
    int result = git_ask(folder, question, "", 0, &output, &length);
    // It can also be "input", which isn't a bool. Git fails then, but not with the 1 for a setting that isn't there.
    bool guesses = result == 0 ? strcmp(output, "true\n") == 0 : result > 1;
    free(output);

    return guesses ? ENDINGS_GUESSED : ENDINGS_KEPT;
}

Conversion *find_conversions(const GitPlace *place, const char *paths, size_t length, size_t count) {
    static const char *const question[] = {"check-attr", "-z",   "--stdin", "filter", "ident", "working-tree-encoding",
                                           "text",       "crlf", "eol",     NULL};
    Conversion *conversions = allocate(count * sizeof *conversions);
    char *output;
    size_t output_length;
    bool found = git_ask_index(place, NULL, question, paths, length, &output, &output_length) == 0;
    const char *next = output;
    const char *end = found ? output + output_length : output;
    bool asked = false;
    Endings usual = ENDINGS_KEPT;

    for (size_t i = 0; i < count; i++) {
        const char *values[ATTRIBUTES];
        bool answered = true;

        for (size_t j = 0; j < ATTRIBUTES; j++) {
            next_field(&next, end); // The path.
            next_field(&next, end); // The attribute.
            values[j] = next_field(&next, end);
            answered &= values[j] != NULL;
        }

        // Without an answer, the text can't be trusted.
        conversions[i] = (Conversion){.opaque = !answered || is_set(values[FILTER]) || is_set(values[IDENT]) ||
                                                is_set(values[ENCODING])};

        if (conversions[i].opaque || read_attributes(values, &conversions[i].endings)) {
            continue;
        }

        usual = asked ? usual : usual_endings(place->folder);
        asked = true;
        conversions[i].endings = usual;
    }

    free(output);

    return conversions;
}
