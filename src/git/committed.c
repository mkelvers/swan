#include "committed.h"

#include "conversions.h"
#include "editor/text/allocate.h"
#include "git.h"

// What Git already has of a file is what was added for the next commit, which can differ from the last one.
static Endings settle_guess(const char *folder, const char *object, const char *text, size_t length) {
    const char *const arguments[] = {"cat-file", "blob", object, NULL};
    char *added;
    size_t added_length;
    bool found = git_ask(folder, arguments, "", 0, &added, &added_length) == 0;
    Endings endings = settle_endings(ENDINGS_GUESSED, found ? added : text, found ? added_length : length);
    free(added);

    return endings;
}

bool committed_text(const char *path, char **text, size_t *length, Endings *endings) {
    // Git has only the path of a link itself.
    char *real = platform_resolve(path);
    char *name = real ? strrchr(real, '/') : NULL;
    *text = NULL;
    *length = 0;
    *endings = ENDINGS_KEPT;

    if (!name || !platform_has_program("git")) {
        free(real);
        return false;
    }

    char *composed = platform_compose(name + 1);
    size_t size = strlen(composed) + sizeof "HEAD:./";
    char *object = allocate(size);
    snprintf(object, size, "HEAD:./%s", composed);
    // The root of the disk keeps its slash.
    name[name == real] = 0;
    Conversion *conversion = find_conversions(real, composed, strlen(composed) + 1, 1);
    // This runs none of the filters that a repository can choose.
    const char *const arguments[] = {"cat-file", "blob", object, NULL};
    bool found = !conversion->opaque && git_ask(real, arguments, "", 0, text, length) == 0;

    if (!found) {
        free(*text);
        *text = NULL;
        *length = 0;
    } else {
        // Without the commit, the rest names what was added.
        *endings = conversion->endings == ENDINGS_GUESSED
                       ? settle_guess(real, object + strlen("HEAD"), *text, *length)
                       : conversion->endings;
    }

    free(conversion);
    free(object);
    free(composed);
    free(real);

    return found;
}
