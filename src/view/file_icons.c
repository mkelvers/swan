#include "file_icons.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <stddef.h>
#include <string.h>
#include <yyjson.h>

typedef struct {
    const char *name;
    const char *value;
    size_t order;
} Entry;
// Sorted by name without regard to case, because `find` halves it.
typedef struct {
    Entry *entries;
    size_t count;
} Table;

static struct {
    bool loaded;
    yyjson_doc *theme;
    yyjson_doc *more;
    Table files; // The key is the name of an icon.
    Table names;
    Table endings; // Without the first dot.
} icons;

static int lower(char letter) {
    return letter >= 'A' && letter <= 'Z' ? letter + 'a' - 'A' : (unsigned char)letter;
}

static int compare(const char *name, size_t length, const char *known) {
    for (size_t i = 0; i < length; i++) {
        // This also stops at the zero byte of the known name.
        if (lower(name[i]) != lower(known[i])) {
            return lower(name[i]) < lower(known[i]) ? -1 : 1;
        }
    }

    return known[length] ? -1 : 0;
}

static int compare_entries(const void *left, const void *right) {
    const Entry *a = left;
    const Entry *b = right;
    int order = compare(a->name, strlen(a->name), b->name);

    return order != 0 ? order : a->order < b->order ? -1 : 1;
}

// If several entries have the name, the first one that was added counts.
static const char *find(const Table *table, const char *name, size_t length) {
    size_t first = 0;
    size_t last = table->count;

    while (first < last) {
        size_t middle = first + (last - first) / 2;

        if (compare(name, length, table->entries[middle].name) <= 0) {
            last = middle;
        } else {
            first = middle + 1;
        }
    }

    return first < table->count && compare(name, length, table->entries[first].name) == 0
               ? table->entries[first].value
               : NULL;
}

static yyjson_doc *read_json(const char *resource) {
    char *path = platform_resource(resource);
    char *bytes = NULL;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT] = "It isn't JSON.";
    yyjson_doc *json = NULL;

    if (platform_read(path, &bytes, &length, &stamp, error)) {
        json = yyjson_read(bytes, length, 0);
        free(bytes);
    }

    if (!json) {
        fprintf(stderr, "swan: %s: %s\n", path, error);
    }

    free(path);

    return json;
}

static void add(Table *table, yyjson_doc *json, const char *key) {
    yyjson_val *object = yyjson_obj_get(yyjson_doc_get_root(json), key);
    table->entries = reallocate(table->entries, (table->count + yyjson_obj_size(object)) * sizeof *table->entries);
    yyjson_obj_iter each = yyjson_obj_iter_with(object);
    yyjson_val *name;

    while ((name = yyjson_obj_iter_next(&each))) {
        yyjson_val *value = yyjson_obj_iter_get_val(name);
        const char *path = yyjson_get_str(yyjson_obj_get(value, "iconPath"));
        const char *slash = path ? strrchr(path, '/') : NULL;
        const char *text = slash ? slash + 1 : yyjson_get_str(value);

        if (text) {
            table->entries[table->count] = (Entry){yyjson_get_str(name), text, table->count};
            table->count++;
        }
    }
}

static void sort(Table *table) {
    if (table->count > 0) {
        qsort(table->entries, table->count, sizeof *table->entries, compare_entries);
    }
}

static void load(void) {
    icons.loaded = true;
    icons.theme = read_json("icons/material-icons.json");
    icons.more = read_json("icons/more.json");
    add(&icons.files, icons.theme, "iconDefinitions");
    add(&icons.names, icons.theme, "fileNames");
    add(&icons.names, icons.more, "fileNames");
    add(&icons.endings, icons.theme, "fileExtensions");
    add(&icons.endings, icons.more, "fileExtensions");
    sort(&icons.files);
    sort(&icons.names);
    sort(&icons.endings);
}

const char *file_icon(const char *name) {
    if (!icons.loaded) {
        load();
    }

    size_t length = strlen(name);

    while (length > 0) {
        const char *icon = find(&icons.names, name, length);

        // The longest ending comes first, because .d.ts isn't just .ts.
        for (size_t i = 0; i < length && !icon; i++) {
            if (name[i] == '.') {
                icon = find(&icons.endings, name + i + 1, length - i - 1);
            }
        }

        const char *file = icon ? find(&icons.files, icon, strlen(icon)) : NULL;

        if (file) {
            return file;
        }

        // Dockerfile.dev is a Dockerfile, and LICENSE-MIT a license.
        do {
            length--;
        } while (length > 0 && name[length] != '.' && name[length] != '-');
    }

    return "file.svg";
}

void stop_file_icons(void) {
    free(icons.files.entries);
    free(icons.names.entries);
    free(icons.endings.entries);
    yyjson_doc_free(icons.theme);
    yyjson_doc_free(icons.more);
    memset(&icons, 0, sizeof icons);
}
