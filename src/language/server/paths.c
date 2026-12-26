#include "paths.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <string.h>

char *uri_for(const char *path) {
    static const char hex[] = "0123456789ABCDEF";
    char *uri = allocate(strlen(path) * 3 + sizeof "file://");
    size_t length = sizeof "file://" - 1;
    memcpy(uri, "file://", length);

    for (const char *byte = path; *byte; byte++) {
        bool plain = (*byte >= 'a' && *byte <= 'z') || (*byte >= 'A' && *byte <= 'Z') ||
                     (*byte >= '0' && *byte <= '9') || strchr("/-._~", *byte);

        if (plain) {
            uri[length++] = *byte;
        } else {
            uri[length++] = '%';
            uri[length++] = hex[(unsigned char)*byte >> 4];
            uri[length++] = hex[(unsigned char)*byte & 0xF];
        }
    }

    uri[length] = 0;

    return uri;
}

static int hex_value(char digit) {
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }

    digit = (char)(digit | 0x20);

    return digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 : -1;
}

char *path_in(const char *uri) {
    if (!uri || strncmp(uri, "file://", 7) != 0) {
        return NULL;
    }

    char *path = duplicate(uri + 7);
    size_t length = 0;

    for (const char *byte = path; *byte; byte++) {
        int high = *byte == '%' ? hex_value(byte[1]) : -1;
        int low = high >= 0 ? hex_value(byte[2]) : -1;
        path[length++] = low >= 0 ? (char)(high << 4 | low) : *byte;
        byte += low >= 0 ? 2 : 0;
    }

    path[length] = 0;

    return path;
}

static bool holds_root(const Language *language, const char *folder) {
    const char *name;

    for (int i = 0; (name = language_setting(language, "roots", i)); i++) {
        char *path = path_join(folder, name);
        bool exists = *name && platform_stamp(path).file != 0;
        free(path);

        if (exists) {
            return true;
        }
    }

    return false;
}

char *find_root(const Language *language, const char *path, bool *in_project) {
    *in_project = true;
    char *folder = duplicate(path);
    char *slash = strrchr(folder, '/');
    size_t own = slash == folder ? 1 : (size_t)(slash - folder);

    while ((slash = strrchr(folder, '/')) && slash != folder) {
        *slash = 0;

        if (holds_root(language, folder)) {
            return folder;
        }
    }

    *in_project = false;
    memcpy(folder, path, own);
    folder[own] = 0;

    return folder;
}
