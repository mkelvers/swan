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

static const char *find(const char *name, size_t length) {
    size_t first = 0;
    size_t last = sizeof file_icons / sizeof *file_icons;

    while (first < last) {
        size_t middle = first + (last - first) / 2;
        int order = compare(name, length, file_icons[middle].name);

        if (order == 0) {
            return file_icons[middle].icon;
        }

        if (order < 0) {
            last = middle;
        } else {
            first = middle + 1;
        }
    }

    return NULL;
}

const char *file_icon(const char *name) {
    size_t length = strlen(name);

    while (length > 0) {
        const char *icon = find(name, length);

        // The longest ending comes first, so that .html.erb isn't just .erb.
        for (size_t i = 1; i < length && !icon; i++) {
            icon = name[i] == '.' ? find(name + i, length - i) : NULL;
        }

        if (icon) {
            return icon;
        }

        // Without its last part, Dockerfile.dev is a Dockerfile and LICENSE-MIT a license.
        do {
            length--;
        } while (length > 0 && name[length] != '.' && name[length] != '-');
    }

    return DEFAULT_ICON;
}
