#include "committed.h"

#include "conversions.h"
#include "editor/text/allocate.h"
#include "git.h"

bool committed_text(const char *path, char **text, size_t *length) {
    // Git has only the path of a link itself.
    char *real = platform_resolve(path);
    char *name = real ? strrchr(real, '/') : NULL;
    *text = NULL;
    *length = 0;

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
    }

    free(conversion);
    free(object);
    free(composed);
    free(real);

    return found;
}
