#include "committed.h"

#include "conversions.h"
#include "editor/text/allocate.h"
#include "git.h"

// What Git already has of a file is what is in the index, which can differ from the last commit.
static Endings settle_guess(const GitPlace *place, const char *name) {
    // The second one is the text of the current branch, which counts while the file has a conflict.
    static const char *const starts[] = {":./", ":2:./"};
    Endings endings = ENDINGS_GUESSED;
    bool found = false;

    for (size_t i = 0; !found && i < sizeof starts / sizeof *starts; i++) {
        size_t size = strlen(starts[i]) + strlen(name) + 1;
        char *object = allocate(size);
        char *text;
        size_t length;
        snprintf(object, size, "%s%s", starts[i], name);
        const char *const arguments[] = {"cat-file", "blob", object, NULL};
        found = git_ask_index(place, NULL, arguments, "", 0, &text, &length) == 0;
        endings = found ? settle_endings(endings, text, length) : endings;
        free(text);
        free(object);
    }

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
    GitPlace place;
    bool opened = git_open(real, &place);
    Conversion *conversion = opened ? find_conversions(&place, composed, strlen(composed) + 1, 1) : NULL;
    // This runs none of the filters that a repository can choose.
    const char *const arguments[] = {"cat-file", "blob", object, NULL};
    bool found = opened && !conversion->opaque && git_ask(real, arguments, "", 0, text, length) == 0;

    if (!found) {
        free(*text);
        *text = NULL;
        *length = 0;
    } else {
        *endings = conversion->endings == ENDINGS_GUESSED ? settle_guess(&place, composed) : conversion->endings;
    }

    git_close(&place);
    free(conversion);
    free(object);
    free(composed);
    free(real);

    return found;
}
