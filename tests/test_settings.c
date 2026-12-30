#include "settings/settings.h"

#include "test.h"

static char problems[1024];

static void hear(const char *problem) {
    size_t length = strlen(problems);
    snprintf(problems + length, sizeof problems - length, "%s\n", problem);
}

static bool reads(const char *text, double font_size, ThemeSetting theme) {
    Settings settings = {0};
    problems[0] = 0;

    return settings_read(text, strlen(text), &settings, hear) && !problems[0] &&
           settings.view.font_size == (float)font_size && settings.view.theme == theme;
}

// Begins with a size of 20 and the light theme.
static bool complains(const char *text, const char *wanted, double font_size, ThemeSetting theme) {
    Settings settings = {.view = {.font_size = 20, .theme = THEME_LIGHT}};
    problems[0] = 0;
    bool readable = settings_read(text, strlen(text), &settings, hear);

    if (strcmp(problems, wanted) != 0) {
        fprintf(stderr, "said: %s", problems);
        return false;
    }

    return readable && settings.view.font_size == (float)font_size && settings.view.theme == theme;
}

static bool is_unreadable(const char *text, const char *wanted) {
    Settings settings = {.view = {.font_size = 20, .theme = THEME_LIGHT}};
    problems[0] = 0;

    return !settings_read(text, strlen(text), &settings, hear) && strstr(problems, wanted) &&
           settings.view.font_size == 20 && settings.view.theme == THEME_LIGHT;
}

static void test_reading(void) {
    CHECK(reads("", 13, THEME_SYSTEM));
    CHECK(reads("# nothing\n", 13, THEME_SYSTEM));
    CHECK(reads("font_size = 8\ntheme = \"dark\"", 8, THEME_DARK));
    CHECK(reads("theme = 'light'\r\nfont_size = 40.0\r\n", 40, THEME_LIGHT));
    CHECK(reads("font_size = 13.5\ntheme = \"system\"\n", 13.5, THEME_SYSTEM));
}

#define WRONG_SIZE "font_size has to be a number from 8 to 40\n"
#define WRONG_THEME "theme has to be \"system\", \"light\" or \"dark\"\n"

static void test_problems(void) {
    // A wrong value stays as it was, and one that is missing is the default.
    static const char *const sizes[] = {"7.9", "41", "\"13\"", "nan", "[13]", "true"};
    static const char *const themes[] = {"\"blue\"", "1", "\"\"", "\"Dark\""};
    char text[64];

    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        snprintf(text, sizeof text, "# Mine\n\nfont_size = %s\n", sizes[i]);
        CHECK(complains(text, "line 3: " WRONG_SIZE, 20, THEME_SYSTEM));
    }

    for (size_t i = 0; i < sizeof themes / sizeof *themes; i++) {
        snprintf(text, sizeof text, "font_size = 30\r\ntheme = %s", themes[i]);
        CHECK(complains(text, "line 2: " WRONG_THEME, 30, THEME_LIGHT));
    }

    CHECK(complains("theme = \"dark\"\n[font_size]\na = 1", "line 2: " WRONG_SIZE, 20, THEME_DARK));
    CHECK(complains("font_size.a = 1", "line 1: " WRONG_SIZE, 20, THEME_SYSTEM));

    // The line is that of the name.
    CHECK(complains("\nfontsize = 14", "line 2: there is no setting called “fontsize”\n", 13, THEME_SYSTEM));
    CHECK(complains("\nfonts = [\n1,\n]", "line 2: there is no setting called “fonts”\n", 13, THEME_SYSTEM));
    CHECK(complains("\n\na.b = 1", "line 3: there is no setting called “a”\n", 13, THEME_SYSTEM));
    CHECK(complains("font_size = 14\n[editor]\nfont_size = 15", "line 2: there is no setting called “editor”\n", 14,
                    THEME_SYSTEM));
    CHECK(complains("\n[[editor]]\na = 1\n[[editor]]", "line 2: there is no setting called “editor”\n", 13,
                    THEME_SYSTEM));

    // Each one is told.
    CHECK(complains("font_size = 1\ntheme = 2\nx = 3\n",
                    "line 1: " WRONG_SIZE "line 2: " WRONG_THEME "line 3: there is no setting called “x”\n", 20,
                    THEME_LIGHT));

    CHECK(is_unreadable("theme = \"dark\"\nfont_size =\n", "line 2"));
    CHECK(is_unreadable("font_size = 13\nfont_size = 14\n", "line 2"));
}

static bool becomes(const char *text, double value, const char *wanted) {
    SettingEdit edit;

    if (!settings_edit(text, strlen(text), SETTING_FONT_SIZE, value, &edit)) {
        return !wanted;
    }

    size_t length;
    char *edited = settings_edited(text, strlen(text), &edit, &length);
    bool same = wanted && strlen(wanted) == length && memcmp(edited, wanted, length) == 0;
    free(edited);

    return same;
}

static void test_editing(void) {
    CHECK(becomes("# Mine\nfont_size = 13 # big\ntheme = \"dark\"\n", 14, "# Mine\nfont_size = 14 # big\ntheme = \"dark\"\n"));
    CHECK(becomes("\"é\"='x'\n  \"font_size\"\t=+1_3.0e0", 9.5, "\"é\"='x'\n  \"font_size\"\t=9.5"));
    CHECK(becomes("a = \"\"\"\nfont_size = 13\n\"\"\"\nfont_size=13#\n", 20, "a = \"\"\"\nfont_size = 13\n\"\"\"\nfont_size=20#\n"));
    CHECK(becomes("font_size = 0xD\r\n#\r\n", 12, "font_size = 12\r\n#\r\n"));
    CHECK(becomes("font_size = 100\nother = 1\n", 14, "font_size = 14\nother = 1\n"));
    CHECK(becomes("font_size = 13", (double)14.1f, "font_size = 14.1"));

    // Without one it gets a line of its own, outside every table.
    CHECK(becomes("", 14, "font_size = 14\n"));
    CHECK(becomes("# font_size = 13", 14, "# font_size = 13\nfont_size = 14\n"));
    CHECK(becomes("theme = \"dark\"\r\n", 14, "theme = \"dark\"\r\nfont_size = 14\r\n"));
    CHECK(becomes("[a]\nfont_size = 1\n", 14, "font_size = 14\n[a]\nfont_size = 1\n"));

    // Nothing changes without a reason.
    CHECK(becomes("# Mine", 13, "# Mine") && becomes("font_size = 14.0", 14, "font_size = 14.0"));

    CHECK(becomes("font_size = ", 14, NULL) && becomes("theme = \"dark\nfont_size = 13", 14, NULL));
    CHECK(becomes("font_size = \"13\"", 14, NULL) && becomes("font_size = [\n13]", 14, NULL));
}

static void test_new_file(void) {
    char *text = settings_template();
    CHECK(reads(text, 13, THEME_SYSTEM));

    CHECK(strstr(text, "# font_size: The size of the text, from 8 to 40. The default is 13.\n"));
    CHECK(strstr(text, "# theme: Light or dark colours. With \"system\", Swan follows the Mac. It can be \"system\", "
                       "\"light\" or \"dark\". The default is \"system\".\n"));

    for (const char *line = text; *line; line = strchr(line, '\n') + 1) {
        CHECK(line[0] == '#' && strchr(line, '\n'));
    }

    free(text);
}

int main(void) {
    test_reading();
    test_problems();
    test_editing();
    test_new_file();
    printf("settings: passed\n");
}
