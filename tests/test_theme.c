#include "view/theme.h"

#include "test.h"

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "build/%s", name);

    return strdup(path);
}

static bool complains(const char *text, const char *wanted) {
    Theme theme;
    Theme before;
    memset(&theme, 0x5A, sizeof theme);
    before = theme;
    char problem[ERROR_LIMIT] = "";
    bool right = theme_read(text, strlen(text), &theme, problem);

    if (right || strcmp(problem, wanted) != 0) {
        fprintf(stderr, "said: %s\n", problem);
        return false;
    }

    return memcmp(&theme, &before, sizeof theme) == 0;
}

// The text with one line replaced, which the caller frees.
static char *with_line(const char *text, int number, const char *line) {
    const char *start = text;

    for (int i = 1; i < number; i++) {
        start = strchr(start, '\n') + 1;
    }

    char *changed;
    CHECK(asprintf(&changed, "%.*s%s%s", (int)(start - text), text, line, strchr(start, '\n')) > 0);

    return changed;
}

static bool complains_with(const char *text, int number, const char *line, const char *wanted) {
    char *changed = with_line(text, number, line);
    bool right = complains(changed, wanted);
    free(changed);

    return right;
}

static void test_shipped(const char *path) {
    size_t length;
    char *text = read_file(path, &length);
    char *rest = strdup(text);
    char *lines = rest;
    char *line;
    char table[32] = "";
    int table_line = 0;
    size_t count = 0;

    // Swan can't do without any of them.
    for (int number = 1; (line = strsep(&rest, "\n")); number++) {
        char name[32];
        char wanted[ERROR_LIMIT];

        if (sscanf(line, "[%31[a-z]]", table) == 1) {
            table_line = number;
        } else if (sscanf(line, "%31[a-z_] =", name) == 1) {
            char place[32] = "";

            if (table_line) {
                snprintf(place, sizeof place, "line %d: ", table_line);
            }

            snprintf(wanted, sizeof wanted, "%s“%s%s%s” is missing", place, table, *table ? "." : "", name);
            CHECK(complains_with(text, number, "", wanted));
            count++;
        }
    }

    CHECK(count == sizeof(Theme) / sizeof(uint32_t));
    free(lines);
    free(text);
}

static void test_colors(void) {
    size_t length;
    char *text = read_file("build/themes/dark.toml", &length);
    char *changed = with_line(text, 1, "background = '#0a1B2c'");
    Theme theme;
    char problem[ERROR_LIMIT];
    CHECK(theme_read(changed, strlen(changed), &theme, problem) && theme.background == 0x0A1B2CFF);
    free(changed);
    changed = with_line(text, 1, "background = \"#01020304\"");
    CHECK(theme_read(changed, strlen(changed), &theme, problem) && theme.background == 0x01020304);
    free(changed);

    static const char *const wrong[] = {
        "\"\"",
        "\"#\"",
        "\"0B0B0E\"",
        "\"#0B0B0\"",
        "\"#0B0B0E3\"",
        "\"#0B0B0E333\"",
        "\"#0B0B0G\"",
        "\"#0x0B0E\"",
        "\"#+B0B0E\"",
        "\"# B0B0E\"",
        "\"#0B0B0E\\u0000A\"",
        "\"black\"",
        "0x0B0B0E",
        "[\"#0B0B0E\"]",
        "{ r = 1 }",
    };
    static const char wanted[] =
        "line 1: “background” has to be a colour such as \"#0B0B0E\", or \"#F1F1F433\" with opacity";

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        char line[64];
        snprintf(line, sizeof line, "background = %s", wrong[i]);
        CHECK(complains_with(text, 1, line, wanted));
    }

    free(text);
}

static void test_names(void) {
    size_t length;
    char *text = read_file("build/themes/dark.toml", &length);
    CHECK(complains_with(text, 1, "backgruond = \"#0B0B0E\"", "line 1: “backgruond” isn't the name of a colour"));
    CHECK(complains_with(text, 19, "keyword = \"#0B0B0E\"", "line 19: “keyword” isn't the name of a colour"));
    CHECK(complains_with(text, 20, "[code]\nmuted = \"#0B0B0E\"", "line 21: “code.muted” isn't the name of a colour"));
    CHECK(complains_with(text, 20, "[more]\n[code]", "line 20: “more” isn't the name of a colour"));
    CHECK(complains("", "“background” is missing"));
    CHECK(complains("background =\n", "(line 1) missing value"));
    free(text);
}

int main(void) {
    start_themes();
    CHECK(theme_for(true)->background != theme_for(false)->background);
    test_shipped("build/themes/dark.toml");
    test_shipped("build/themes/light.toml");
    test_colors();
    test_names();
    puts("theme: passed");
}
