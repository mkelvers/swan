#include "test.h"

#include <stdbool.h>

#define NAME_LIMIT 128

typedef struct {
    const char *place;
    const char *allowed[12];
} Rule;

static const Rule folders[] = {
    {"src/text/", {"text/"}},
    // The panel only shows the options and runs them. What they do is in the folders, which may use all of Swan.
    {"src/panel/panel.c", {"text/", "editor/", "view/", "panel/", "platform.h", "app.h", "sides.h", "blinking.h",
                           "information.h", "suggesting.h"}},
    {"src/panel/panel.h", {"editor/", "view/"}},
    {"src/panel/option.", {NULL}},
    {"src/panel/", {""}},
    {"src/editor/", {"text/", "editor/", "platform.h"}},
    {"src/view/", {"text/", "editor/", "syntax/", "server/server.h", "server/suggestions.h", "view/", "platform.h"}},
    {"src/files/", {"text/", "files/", "platform.h"}},
    {"src/syntax/", {"text/", "syntax/", "platform.h"}},
    {"src/server/", {"text/", "server/", "syntax/", "platform.h"}},
};
static const Rule libraries[] = {
    {"src/syntax/languages.c", {"tomlc17.h"}},
    {"src/syntax/", {"tree_sitter/api.h"}},
    {"src/server/", {"yyjson.h"}},
};
static const Rule standard = {
    NULL,
    {"assert.h", "inttypes.h", "math.h", "stdbool.h", "stddef.h", "stdatomic.h", "stdint.h", "stdio.h", "stdlib.h",
     "string.h"},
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

static bool is_beside(const char *path, const char *name) {
    char beside[2 * NAME_LIMIT];
    int folder = (int)(strrchr(path, '/') - path);
    snprintf(beside, sizeof beside, "%.*s/%s", folder, path, name);
    FILE *file = fopen(beside, "rb");

    if (file) {
        fclose(file);
    }

    return file;
}

static bool may_include(const char *path, const char *line) {
    char name[NAME_LIMIT];
    bool in_folder = strchr(path + strlen("src/"), '/');

    if (sscanf(line, "#include <%127[^>]", name) == 1) {
        return allows(&standard, name) || allows(find_rule(libraries, 3, path), name);
    }

    if (!in_folder || sscanf(line, "#include \"%127[^\"]", name) != 1) {
        return true;
    }

    return is_beside(path, name) || allows(find_rule(folders, sizeof folders / sizeof *folders, path), name);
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
    CHECK(may_include("src/view/a.c", "#include \"server/server.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"server/messages.h\""));
    CHECK(!may_include("src/text/a.c", "#include \"platform.h\""));
    CHECK(may_include("src/text/a.c", "#include \"walk.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"sides.h\""));
    CHECK(!may_include("src/view/a.c", "#include \"app.h\""));
    CHECK(!may_include("src/panel/panel.c", "#include \"opening.h\""));
    CHECK(may_include("src/panel/workspace/a.c", "#include \"opening.h\""));
    CHECK(!may_include("src/unknown/a.c", "#include \"text/buffer.h\""));
    CHECK(!may_include("src/app.c", "#include <unistd.h>"));
    CHECK(!may_include("src/app.c", "#include <yyjson.h>"));
    CHECK(may_include("src/server/server.c", "#include <yyjson.h>"));
    int wrong = 0;

    for (int i = 1; i < count; i++) {
        wrong += count_wrong(paths[i]);
    }

    CHECK(wrong == 0);
    printf("includes: passed, %d files\n", count - 1);
}
