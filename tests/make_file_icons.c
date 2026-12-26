#include "test.h"

#include <ctype.h>
#include <stdbool.h>
#include <yyjson.h>

#define LIMIT 4096
#define NAME_LIMIT 64

typedef struct {
    char name[NAME_LIMIT];
    char icon[NAME_LIMIT];
} Entry;
typedef struct {
    Entry entries[LIMIT];
    size_t count;
} Table;

// What Material Icon Theme gives no icon, with the one of its icons that fits best.
static const struct {
    const char *icon;
    const char *names;
} more[] = {
    {"ahk2", ".ah2 .ahk2"},
    {"bashly", "bashly.yaml bashly.yml"},
    {"bashly-strings", "bashly-strings.yaml bashly-strings.yml"},
    {"console", ".bash_history .zsh_history"},
    {"container", ".devcontainer.json devcontainer-lock.json devcontainer.json"},
    {"database", ".cypher .duckdb .surql"},
    {"dll", ".dylib"},
    {"document", ".numbers .org .pages"},
    {"erlang", ".app.src .escript .hrl .xrl .yrl rebar.config"},
    {"font", ".otc"},
    {"forth", ".forth"},
    {"github-sponsors", "funding.yml"},
    {"image", ".j2k .jp2 .qoi"},
    {"javascript", ".jsm"},
    {"javascript-map", ".map"},
    {"json", ".jsonnet"},
    {"key", ".p12 .pfx"},
    {"license", "notice"},
    {"lisp", ".el .fnl"},
    {"log", ".err .out"},
    {"lua", ".rockspec"},
    {"matlab", ".mat"},
    {"nim", ".nims"},
    {"prolog", ".prolog"},
    {"python", ".pyx"},
    {"r", ".rdata"},
    {"rojo", ".project.json"},
    {"salesforce", ".apex .trigger"},
    {"settings", ".kdl .xcconfig"},
    {"shader", ".metal"},
    {"solidity", ".vy"},
    {"systemd", ".automount .mount .service .slice .socket .swap .target .timer"},
    {"xml", ".entitlements"},
    {"zip", ".ear .pkg .war"},
};
// Folders have arrows, as Swan doesn't use the theme's folders.
static const struct {
    const char *name;
    const char *line;
} arrows[] = {{"arrow_down", "M3.5 6 8 10.5 12.5 6"}, {"arrow_right", "M6 3.5 10.5 8 6 12.5"}};

static const char *find(const Table *table, const char *name) {
    for (size_t i = 0; i < table->count; i++) {
        if (strcasecmp(table->entries[i].name, name) == 0) {
            return table->entries[i].icon;
        }
    }

    return NULL;
}

// The first one to give a name its icon wins.
static bool put(Table *table, const char *name, const char *icon) {
    if (find(table, name)) {
        return false;
    }

    CHECK(table->count < LIMIT && strlen(name) < NAME_LIMIT && strlen(icon) < NAME_LIMIT);
    Entry *entry = &table->entries[table->count++];
    strcpy(entry->icon, icon);

    for (size_t i = 0; i <= strlen(name); i++) {
        entry->name[i] = (char)tolower((unsigned char)name[i]);
    }

    return true;
}

static void read_names(yyjson_val *root, const char *key, const char *before, Table *table) {
    yyjson_val *names = yyjson_obj_get(root, key);
    CHECK(yyjson_obj_size(names) > 1000);
    yyjson_obj_iter each = yyjson_obj_iter_with(names);
    yyjson_val *name;

    while ((name = yyjson_obj_iter_next(&each))) {
        char text[NAME_LIMIT];
        const char *icon = yyjson_get_str(yyjson_obj_iter_get_val(name));
        CHECK(icon && snprintf(text, sizeof text, "%s%s", before, yyjson_get_str(name)) < NAME_LIMIT);

        // Some also need a folder, which Swan doesn't look at.
        if (!strchr(text, '/')) {
            put(table, text, icon);
        }
    }
}

static void add_more(Table *names, Table *endings) {
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
        char *list = strdup(more[i].names);
        char *rest = list;
        char *name;

        while ((name = strsep(&rest, " "))) {
            if (!put(name[0] == '.' ? endings : names, name, more[i].icon)) {
                fprintf(stderr, "%s: Material Icon Theme has it now\n", name);
            }
        }

        free(list);
    }
}

static int compare(const void *a, const void *b) {
    return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name);
}

static void print_table(const char *name, Table *table) {
    qsort(table->entries, table->count, sizeof *table->entries, compare);
    printf("static const NamedIcon %s[] = {\n", name);

    for (size_t i = 0; i < table->count; i++) {
        printf("    {\"%s\", \"%s\"},\n", table->entries[i].name, table->entries[i].icon);
    }

    printf("};\n");
}

static void print_shape(yyjson_val *icons, const char *folder, const char *icon) {
    char path[1024];
    size_t length;
    // The path begins at another folder, as in ./../icons/c.svg, and differs from the name for copies of an icon.
    const char *file = yyjson_get_str(yyjson_obj_get(yyjson_obj_get(icons, icon), "iconPath"));
    CHECK(file && snprintf(path, sizeof path, "%s/%s", folder, strrchr(file, '/') + 1) < (int)sizeof path);
    char *svg = read_file(path, &length);
    char *opacity = strstr(svg, " fill-opacity=");

    // macOS multiplies this with the opacity of each shape inside, which makes one icon invisible.
    if (opacity && opacity < strchr(svg, '>')) {
        size_t extra = strcspn(opacity + 1, " >") + 1;
        memmove(opacity, opacity + extra, length - (size_t)(opacity - svg) - extra + 1);
        length -= extra;
    }

    printf("    {\"%s\",\n     \"", icon);

    for (size_t i = 0; i < length; i++) {
        if (svg[i] == '\n') {
            printf("%s", i + 1 < length ? "\"\n     \"" : "");
        } else {
            printf("%s%c", svg[i] == '"' || svg[i] == '\\' ? "\\" : "", svg[i]);
        }
    }

    printf("\"},\n");
    free(svg);
}

static void print_shapes(yyjson_val *root, const char *folder, const Table *names, const Table *endings) {
    static Table icons;
    put(&icons, "file", "");

    for (size_t i = 0; i < names->count; i++) {
        put(&icons, names->entries[i].icon, "");
    }

    for (size_t i = 0; i < endings->count; i++) {
        put(&icons, endings->entries[i].icon, "");
    }

    qsort(icons.entries, icons.count, sizeof *icons.entries, compare);
    printf("static const struct {\n    const char *name, *svg;\n} icon_shapes[] = {\n");

    for (size_t i = 0; i < icons.count; i++) {
        print_shape(yyjson_obj_get(root, "iconDefinitions"), folder, icons.entries[i].name);
    }

    for (size_t i = 0; i < sizeof arrows / sizeof *arrows; i++) {
        printf("    {\"%s\",\n     \"<svg xmlns='http://www.w3.org/2000/svg' viewBox='1 1 14 14'><path d='%s' fill='none' "
               "stroke='#fff' stroke-width='1.5' stroke-linecap='round' stroke-linejoin='round'/></svg>\"},\n",
               arrows[i].name, arrows[i].line);
    }

    printf("};\n");
}

int main(int count, char **arguments) {
    static Table names;
    static Table endings;
    size_t length;
    CHECK(count == 4);
    char *theme = read_file(arguments[1], &length);
    yyjson_doc *json = yyjson_read(theme, length, 0);
    CHECK(json);
    yyjson_val *root = yyjson_doc_get_root(json);
    read_names(root, "fileNames", "", &names);
    read_names(root, "fileExtensions", ".", &endings);
    add_more(&names, &endings);
    printf("// Made by `just file-icons` from Material Icon Theme. See ICON-LICENSE.txt.\n#pragma once\n");

    if (strcmp(arguments[3], "names") == 0) {
        printf("typedef struct {\n    const char *name, *icon;\n} NamedIcon;\n");
        print_table("icon_names", &names);
        print_table("icon_endings", &endings);
    } else {
        print_shapes(root, arguments[2], &names, &endings);
    }

    yyjson_doc_free(json);
    free(theme);
}
