#include "languages.h"

#include <stddef.h>
#include <string.h>

typedef struct {
    const char *const *endings;
    const struct TSLanguage *(*grammar)(void);
} Language;

#include "language_list.h"

const struct TSLanguage *language_for(const char *path) {
    size_t length = strlen(path);

    for (size_t i = 0; i < sizeof languages / sizeof *languages; i++) {
        for (const char *const *ending = languages[i].endings; *ending; ending++) {
            size_t size = strlen(*ending);

            if (length > size && strcmp(path + length - size, *ending) == 0) {
                return languages[i].grammar();
            }
        }
    }

    return NULL;
}
