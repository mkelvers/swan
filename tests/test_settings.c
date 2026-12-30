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

static bool complains(const char *text, const char *wanted) {
    Settings settings = {.view = {.font_size = -1, .theme = THEME_LIGHT}};
    problems[0] = 0;
    bool right = settings_read(text, strlen(text), &settings, hear);

    if (!strstr(problems, wanted)) {
        fprintf(stderr, "said: %s", problems);
        return false;
    }

    return !right && settings.view.font_size == -1 && settings.view.theme == THEME_LIGHT;
}

static void test_reading(void) {
    CHECK(reads("", 13, THEME_SYSTEM));
    CHECK(reads("# nothing\n", 13, THEME_SYSTEM));
    CHECK(reads("font_size = 8\ntheme = \"dark\"", 8, THEME_DARK));
    CHECK(reads("theme = 'light'\r\nfont_size = 40.0\r\n", 40, THEME_LIGHT));
    CHECK(reads("font_size = 13.5\ntheme = \"system\"\n", 13.5, THEME_SYSTEM));
}

static void test_problems(void) {
    static const char size[] = "font_size has to be a number from 8 to 40\n";
    static const char theme[] = "theme has to be \"system\", \"light\" or \"dark\"\n";
    CHECK(complains("font_size = 7.9", size) && complains("font_size = 41", size));
    CHECK(complains("font_size = \"13\"", size) && complains("font_size = nan", size));
    CHECK(complains("[font_size]\na = 1", size) && complains("font_size = [13]", size));
    CHECK(complains("theme = \"blue\"", theme) && complains("theme = 1", theme) && complains("theme = \"\"", theme));
    CHECK(complains("fontsize = 13", "there is no setting called “fontsize”"));
    CHECK(complains("[editor]\nfont_size = 13", "there is no setting called “editor”"));
    CHECK(complains("theme = \"dark\"\nfont_size =\n", "line 2"));
    CHECK(complains("font_size = 13\nfont_size = 14\n", "line 2"));

    // Each one is told.
    CHECK(complains("font_size = 1\ntheme = 2\nx = 3\n", size) && strstr(problems, theme) && strstr(problems, "“x”"));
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
