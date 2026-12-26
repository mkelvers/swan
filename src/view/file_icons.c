#include "file_icons.h"

#include "file_icons_table.h"

#include <stddef.h>
#include <string.h>

static int compare(const char *name, size_t length, const char *known) {
    for (size_t i = 0; i < length; i++) {
        unsigned char letter = (unsigned char)name[i];
        letter = letter >= 'A' && letter <= 'Z' ? (unsigned char)(letter + 'a' - 'A') : letter;

        // This also stops at the end of the known name.
        if (letter != (unsigned char)known[i]) {
            return letter < (unsigned char)known[i] ? -1 : 1;
        }
    }

    return known[length] ? -1 : 0;
}

static const Icon *find(const NamedIcon *icons, size_t count, const char *name, size_t length) {
    size_t first = 0;
    size_t last = count;

    while (first < last) {
        size_t middle = first + (last - first) / 2;
        int order = compare(name, length, icons[middle].name);

        if (order == 0) {
            return &icons[middle].icon;
        }

        if (order < 0) {
            last = middle;
        } else {
            first = middle + 1;
        }
    }

    return NULL;
}

Icon file_icon(const char *name) {
    size_t length = strlen(name);

    while (length > 0) {
        const Icon *icon = find(icon_names, sizeof icon_names / sizeof *icon_names, name, length);

        // The longest ending comes first, so that .blade.php isn't just .php.
        for (size_t i = 0; i < length && !icon; i++) {
            if (name[i] == '.' || name[i] == '_' || name[i] == '-') {
                icon = find(icon_endings, sizeof icon_endings / sizeof *icon_endings, name + i, length - i);
            }
        }

        if (icon) {
            return *icon;
        }

        // Without its last part, Dockerfile.dev is a Dockerfile and LICENSE-MIT a license.
        do {
            length--;
        } while (length > 0 && name[length] != '.' && name[length] != '-');
    }

    return default_icon;
}
