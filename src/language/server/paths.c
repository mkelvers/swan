#include "paths.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <stdint.h>
#include <string.h>
#include <tomlc17.h>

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

static bool is_there(const char *file, const char *rest) {
    return platform_stamp(file).file != 0;
}

static bool lists(toml_datum_t folders, const char *rest) {
    for (int i = 0; folders.type == TOML_ARRAY && i < folders.u.arr.size; i++) {
        toml_datum_t value = folders.u.arr.elem[i];
        const char *folder = value.type == TOML_STRING ? value.u.s : "";
        folder += strncmp(folder, "./", 2) == 0 ? 2 : 0;
        size_t length = strlen(folder);
        length -= length > 0 && folder[length - 1] == '/' ? 1 : 0;

        if (length > 0 && strncmp(rest, folder, length) == 0 && rest[length] == '/') {
            return true;
        }
    }

    return false;
}

// Decides like Cargo, where naming a member wins over excluding a folder that it is in.
static bool is_cargo_workspace(const char *file, const char *rest) {
    char *text;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (!platform_read(file, &text, &length, &stamp, error)) {
        return false;
    }

    toml_result_t manifest = toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);
    toml_datum_t workspace = manifest.ok ? toml_get(manifest.toptab, "workspace") : (toml_datum_t){0};
    // What Cargo keeps in the home folder is never part of a workspace there.
    bool holds = workspace.type == TOML_TABLE && strncmp(rest, ".cargo/", 7) != 0 &&
                 (lists(toml_get(workspace, "members"), rest) || !lists(toml_get(workspace, "exclude"), rest));
    toml_free(manifest);
    free(text);

    return holds;
}

static bool is_workspace(const char *file, const char *rest) {
    return strcmp(strrchr(file, '/'), "/Cargo.toml") == 0 ? is_cargo_workspace(file, rest) : is_there(file, rest);
}

static bool holds(const Language *language, const char *setting, const char *folder, const char *rest,
                  bool (*counts)(const char *file, const char *rest)) {
    const char *name;

    for (int i = 0; (name = language_setting(language, setting, i)); i++) {
        char *file = path_join(folder, name);
        bool found = *name && counts(file, rest);
        free(file);

        if (found) {
            return true;
        }
    }

    return false;
}

static char *nearest_folder(const Language *language, const char *setting, const char *path,
                            bool (*counts)(const char *file, const char *rest)) {
    char *folder = duplicate(path);

    for (char *slash; (slash = strrchr(folder, '/')) && slash != folder;) {
        *slash = 0;

        if (holds(language, setting, folder, path + (slash - folder) + 1, counts)) {
            return folder;
        }
    }

    free(folder);

    return NULL;
}

char *find_root(const Language *language, const char *path, bool *in_project) {
    char *root = nearest_folder(language, "workspaces", path, is_workspace);
    root = root ? root : nearest_folder(language, "roots", path, is_there);
    *in_project = root;

    if (!root) {
        root = duplicate(path);
        char *slash = strrchr(root, '/');
        slash[slash == root] = 0;
    }

    return root;
}

char *without_folder_links(const char *path) {
    char *folder = duplicate(path);
    *strrchr(folder, '/') = 0;
    char *real = platform_resolve(*folder ? folder : "/");
    char *result = real ? path_join(strcmp(real, "/") == 0 ? "" : real, strrchr(path, '/') + 1) : NULL;
    free(folder);
    free(real);

    return result;
}
