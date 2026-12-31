#include "view/theme.h"

#include "test.h"

char *platform_resource(const char *name) {
    char path[64];
    snprintf(path, sizeof path, "build/%s", name);

    return strdup(path);
}

static bool complains_from(const char *text, const ThemeFile *standard, const char *wanted) {
    ThemeFile theme;
    ThemeFile before;
    memset(&theme, 0x5A, sizeof theme);
    memcpy(&before, &theme, sizeof theme);
    char problem[ERROR_LIMIT] = "";
    bool right = theme_read(text, strlen(text), standard, &theme, problem);

    if (right || strcmp(problem, wanted) != 0) {
        fprintf(stderr, "said: %s\n", problem);
        return false;
    }

    return memcmp(&theme, &before, sizeof theme) == 0;
}

static bool complains(const char *text, const char *wanted) {
    return complains_from(text, NULL, wanted);
}

// The caller frees it.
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

static void test_shipped(const char *text) {
    char *rest = strdup(text);
    char *lines = rest;
    char *line;
    char mode[32] = "";
    int mode_line = 0;
    size_t count = 0;

    for (int number = 1; (line = strsep(&rest, "\n")); number++) {
        char name[64];
        char wanted[ERROR_LIMIT];

        if (sscanf(line, "[%31[a-z]]", mode) == 1) {
            mode_line = number;
        } else if (*mode && sscanf(line, "%63[a-z_.] =", name) == 1) {
            snprintf(wanted, sizeof wanted, "line %d: “%s.%s” is missing", mode_line, mode, name);
            CHECK(complains_with(text, number, "", wanted));
            count++;
        }
    }

    CHECK(count == 2 * sizeof(Theme) / sizeof(uint32_t));
    free(lines);
}

static void test_colors(const char *text) {
    char *changed = with_line(text, 4, "window.background = '#0a1B2c'");
    ThemeFile theme;
    char problem[ERROR_LIMIT];
    CHECK(theme_read(changed, strlen(changed), NULL, &theme, problem) && theme.dark.background == 0x0A1B2CFF);
    free(changed);
    changed = with_line(text, 4, "window.background = \"#01020304\"");
    CHECK(theme_read(changed, strlen(changed), NULL, &theme, problem) && theme.dark.background == 0x01020304);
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
        "line 4: “dark.window.background” has to be a colour such as \"#0B0B0E\", or \"#F1F1F433\" with opacity";

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        char line[64];
        snprintf(line, sizeof line, "window.background = %s", wrong[i]);
        CHECK(complains_with(text, 4, line, wanted));
    }
}

static void test_names(const char *text) {
    CHECK(complains_with(text, 4, "window.backgruond = '#0B0B0E'",
                         "line 4: “dark.window.backgruond” isn't the name of a colour"));
    CHECK(complains_with(text, 4, "window.muted = '#0B0B0E'",
                         "line 4: “dark.window.muted” isn't the name of a colour"));
    CHECK(complains_with(text, 4, "windows.panel = '#0B0B0E'", "line 4: “dark.windows” isn't a section of a theme"));
    CHECK(complains_with(text, 4, "background = '#0B0B0E'", "line 4: “dark.background” isn't a section of a theme"));
    CHECK(complains_with(text, 1, "", "“name” is missing"));
    CHECK(complains_with(text, 1, "name = 'Swan'\nwindow.panel = '#0B0B0E'", "line 2: “window” isn't a part of a theme"));
    CHECK(complains("background =\n", "(line 1) missing value"));
    CHECK(complains("name = 'A'\n[dark]\n", "it needs [dark] and [light]"));
}

static void test_custom(void) {
    const ThemeFile *own = own_theme();
    ThemeFile theme;
    char problem[ERROR_LIMIT];
    const char *dark = "name = \"Nord\"\n[dark]\nwindow.background = \"#2E3440\"\ncode.keyword = \"#81A1C1\"\n";
    CHECK(theme_read(dark, strlen(dark), own, &theme, problem));
    CHECK(strcmp(theme.name, "Nord") == 0 && theme.has_dark && !theme.has_light);
    CHECK(theme.dark.background == 0x2E3440FF && theme.dark.kinds[KIND_KEYWORD] == 0x81A1C1FF);
    CHECK(theme.dark.panel == own->dark.panel && memcmp(&theme.light, &theme.dark, sizeof theme.dark) == 0);

    const char *light = "name = 'Paper'\n[light.window]\nbackground = \"#F0F0E8\"\n";
    CHECK(theme_read(light, strlen(light), own, &theme, problem) && !theme.has_dark && theme.has_light);
    CHECK(theme.dark.background == 0xF0F0E8FF && theme.dark.panel == own->light.panel);

    const char *both = "name = 'Both'\n[light]\ntext.link = \"#010101\"\n[dark]\ntext.link = \"#020202\"\n";
    CHECK(theme_read(both, strlen(both), own, &theme, problem) && theme.has_dark && theme.has_light);
    CHECK(theme.light.link == 0x010101FF && theme.light.background == own->light.background);
    CHECK(theme.dark.link == 0x020202FF && theme.dark.background == own->dark.background);

    use_theme(&theme);
    CHECK(theme_for(true)->link == 0x020202FF && theme_for(false)->link == 0x010101FF);
    use_theme(own);

#define WRONG_NAME "line 1: “name” has to be text in quotes on one line, of up to 128 bytes"
    CHECK(complains_from("name = 'A'\n", own, "it needs [dark] or [light]"));
    CHECK(complains_from("[dark]\n", own, "“name” is missing"));
    CHECK(complains_from("name = 1\n[dark]\n", own, WRONG_NAME));
    CHECK(complains_from("name = ''\n[dark]\n", own, WRONG_NAME));
    CHECK(complains_from("name = '  '\n[dark]\n", own, WRONG_NAME));
    CHECK(complains_from("name = \"a\\nb\"\n[dark]\n", own, WRONG_NAME));
    CHECK(complains_from("name = 'A'\ndark = 1\n", own, "line 2: “dark” has to be a section"));
    CHECK(complains_from("name = 'A'\n[light]\nwindow = 1\n", own, "line 3: “light.window” has to be a section"));
    char text[256];
    snprintf(text, sizeof text, "name = '%0129d'\n[dark]\n", 0);
    CHECK(complains_from(text, own, WRONG_NAME));
    snprintf(text, sizeof text, "name = '%0128d'\n[dark]\n", 0);
    CHECK(theme_read(text, strlen(text), own, &theme, problem) && strlen(theme.name) == 128);
}

int main(void) {
    size_t length;
    char *text = read_file("build/themes/swan.toml", &length);
    start_themes();
    CHECK(theme_for(true)->background < theme_for(false)->background);
    CHECK(strcmp(own_theme()->name, THEME_DEFAULT) == 0);
    test_shipped(text);
    test_colors(text);
    test_names(text);
    test_custom();
    free(text);
    puts("theme: passed");
}
