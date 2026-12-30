#include "test.h"

#include <stdbool.h>

#define NAME_LIMIT 128

typedef struct {
    const char *place;
    const char *allowed[12];
} Rule;

static const Rule folders[] = {
    {"src/editor/text/", {"editor/text/"}},
    {"src/language/syntax/", {"editor/text/", "language/syntax/", "platform/platform.h"}},
    {"src/language/server/", {"editor/text/", "language/server/", "language/syntax/", "platform/platform.h"}},
    {"src/language/", {""}},
    {"src/actions/action.", {"actions/action."}},
    // An action may use all of Swan.
    {"src/actions/", {""}},
    {"src/editor/", {"editor/", "platform/platform.h"}},
    {"src/view/",
     {"editor/", "git/", "language/syntax/", "language/server/server.h", "language/server/suggestions.h", "view/",
      "generated/view_settings.h", "platform/platform.h"}},
    {"src/documents/document.", {"editor/text/", "documents/document.", "documents/recovery.", "platform/platform.h"}},
    {"src/documents/recovery.", {"editor/text/", "documents/recovery.", "platform/platform.h"}},
    {"src/documents/", {""}},
    {"src/git/", {"editor/text/", "git/", "platform/platform.h"}},
    {"src/sidebar/tree.", {"editor/text/", "git/", "sidebar/tree.", "platform/platform.h"}},
    {"src/sidebar/tracking.", {"editor/text/", "git/", "sidebar/tracking.", "sidebar/tree.", "platform/platform.h"}},
    {"src/sidebar/", {""}},
    // It runs during the build, before Swan is there.
    {"src/settings/building/", {NULL}},
    {"src/settings/settings.",
     {"editor/text/", "generated/settings.", "generated/settings_table.h", "settings/settings.", "platform/platform.h"}},
    {"src/settings/", {""}},
    {"src/platform/", {"editor/text/"}},
};
static const Rule libraries[] = {
    {"src/language/syntax/languages.c", {"tomlc17.h"}},
    {"src/settings/building/", {"ctype.h", "stdarg.h", "tomlc17.h"}},
    {"src/settings/settings.", {"tomlc17.h"}},
    {"src/editor/keymap.", {"tomlc17.h"}},
    {"src/language/syntax/", {"tree_sitter/api.h"}},
    {"src/language/server/options.", {"tomlc17.h", "yyjson.h"}},
    {"src/language/server/paths.", {"tomlc17.h"}},
    {"src/language/server/", {"yyjson.h"}},
    {"src/view/file_icons.", {"yyjson.h"}},
    {"src/view/theme.", {"tomlc17.h"}},
};
static const Rule standard = {
    NULL,
    {"assert.h", "inttypes.h", "math.h", "stdbool.h", "stddef.h", "stdatomic.h", "stdint.h", "stdio.h", "stdlib.h",
     "string.h", "time.h"},
};

static bool allows(const Rule *rule, const char *name) {
    for (int i = 0; rule && i < 12 && rule->allowed[i]; i++) {
        if (strncmp(name, rule->allowed[i], strlen(rule->allowed[i])) == 0) {
            return true;
        }
    }

    return false;
}

static const Rule *find_rule(const Rule *rules, size_t count, const char *place) {
    for (size_t i = 0; i < count; i++) {
        if (strncmp(place, rules[i].place, strlen(rules[i].place)) == 0) {
            return &rules[i];
        }
    }

    return NULL;
}

static bool exists(const char *path) {
    FILE *file = fopen(path, "rb");

    if (file) {
        fclose(file);
    }

    return file;
}

// Only src/settings knows all settings. Any other folder gets no more than its own.
static bool is_for_others(const char *path, const char *name) {
    char part[NAME_LIMIT];
    size_t folder = strcspn(path + strlen("src/"), "/");

    if (strncmp(path, "src/settings/", strlen("src/settings/")) == 0) {
        return false;
    }

    if (strcmp(name, "settings/settings.h") == 0 || strcmp(name, "generated/settings.h") == 0 ||
        strcmp(name, "generated/settings_table.h") == 0) {
        return true;
    }

    return path[strlen("src/") + folder] && sscanf(name, "generated/%127[a-z]_settings.h", part) == 1 &&
           (strlen(part) != folder || strncmp(path + strlen("src/"), part, folder) != 0);
}

static bool may_include(const char *path, const char *line) {
    char name[NAME_LIMIT];
    bool in_folder = strchr(path + strlen("src/"), '/');

    if (sscanf(line, "#include <%127[^>]", name) == 1) {
        return allows(&standard, name) || allows(find_rule(libraries, sizeof libraries / sizeof *libraries, path), name);
    }

    if (sscanf(line, "#include \"%127[^\"]", name) != 1) {
        return true;
    }

    if (is_for_others(path, name)) {
        return false;
    }

    if (!in_folder) {
        return true;
    }

    char beside[2 * NAME_LIMIT];
    int folder = (int)(strrchr(path, '/') - path);
    snprintf(beside, sizeof beside, "%.*s/%s", folder, path, name);
    const char *full_name = exists(beside) ? beside + strlen("src/") : name;

    return allows(find_rule(folders, sizeof folders / sizeof *folders, path), full_name);
}

static int count_wrong(const char *path) {
    size_t length;
    char *text = read_file(path, &length);
    char *rest = text;
    char *line;
    int wrong = 0;

    for (int number = 1; (line = strsep(&rest, "\n")); number++) {
        if (!may_include(path, line)) {
            fprintf(stderr, "%s:%d: may not have %s\n", path, number, line);
            wrong++;
        }
    }

    free(text);

    return wrong;
}

int main(int count, char **paths) {
    CHECK(count > 1);
    CHECK(may_include("src/view/a.c", "#include \"language/server/server.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"language/server/messages.h\""));
    CHECK(!may_include("src/editor/text/a.c", "#include \"platform/platform.h\""));
    CHECK(may_include("src/editor/text/a.c", "#include \"walk.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"sides.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"app.h\""));
    CHECK(!may_include("src/actions/action.c", "#include \"documents/opening.h\""));
    CHECK(may_include("src/actions/workspace/a.c", "#include \"documents/opening.h\""));
    CHECK(!may_include("src/documents/document.c", "#include \"opening.h\""));
    CHECK(may_include("src/documents/opening.c", "#include \"document.h\""));
    CHECK(!may_include("src/sidebar/tree.c", "#include \"sides.h\""));
    CHECK(!may_include("src/settings/settings.c", "#include \"sides.h\""));
    CHECK(may_include("src/settings/applying.c", "#include \"sides.h\""));
    CHECK(may_include("src/settings/settings.c", "#include \"generated/settings_table.h\""));
    CHECK(!may_include("src/settings/building/a.c", "#include \"editor/text/allocate.h\""));
    CHECK(may_include("src/view/a.c", "#include \"generated/view_settings.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"generated/editor_settings.h\""));
    CHECK(!may_include("src/language/a.c", "#include \"generated/view_settings.h\""));
    CHECK(!may_include("src/language/a.c", "#include \"settings/settings.h\""));
    CHECK(may_include("src/language/a.c", "#include \"settings/applying.h\""));
    CHECK(may_include("src/sides.c", "#include \"generated/view_settings.h\""));
    CHECK(!may_include("src/sides.c", "#include \"generated/settings.h\""));
    CHECK(!may_include("src/language/server/a.c", "#include \"language/suggesting.h\""));
    CHECK(may_include("src/language/suggesting.c", "#include \"language/server/server.h\""));
    CHECK(!may_include("src/unknown/a.c", "#include \"editor/text/buffer.h\""));
    CHECK(!may_include("src/app.c", "#include <unistd.h>"));
    CHECK(!may_include("src/app.c", "#include <yyjson.h>"));
    CHECK(may_include("src/language/server/server.c", "#include <yyjson.h>"));
    CHECK(!may_include("src/view/draw.c", "#include <yyjson.h>"));
    CHECK(!may_include("src/editor/editor.c", "#include <tomlc17.h>"));
    int wrong = 0;

    for (int i = 1; i < count; i++) {
        wrong += count_wrong(paths[i]);
    }

    CHECK(wrong == 0);
    printf("includes: passed, %d files\n", count - 1);
}
