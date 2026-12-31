#include "settings/settings.h"

#include "test.h"

static char problems[1024];

static void hear(const char *problem) {
    size_t length = strlen(problems);
    snprintf(problems + length, sizeof problems - length, "%s\n", problem);
}

static bool reads(const char *text, double font_size, AppearanceSetting appearance) {
    Settings settings = {0};
    problems[0] = 0;

    return settings_read(text, strlen(text), &settings, hear) && !problems[0] &&
           settings.view.font_size == (float)font_size && settings.view.appearance == appearance;
}

// Before `text`, the size is 20 and the appearance light.
static bool complains(const char *text, const char *wanted, double font_size, AppearanceSetting appearance) {
    Settings settings = {.view = {.font_size = 20, .appearance = APPEARANCE_LIGHT}};
    problems[0] = 0;
    bool readable = settings_read(text, strlen(text), &settings, hear);

    if (strcmp(problems, wanted) != 0) {
        fprintf(stderr, "said: %s", problems);
        return false;
    }

    return readable && settings.view.font_size == (float)font_size && settings.view.appearance == appearance;
}

static bool is_unreadable(const char *text, const char *wanted) {
    Settings settings = {.view = {.font_size = 20, .appearance = APPEARANCE_LIGHT}};
    problems[0] = 0;

    return !settings_read(text, strlen(text), &settings, hear) && strstr(problems, wanted) &&
           settings.view.font_size == 20 && settings.view.appearance == APPEARANCE_LIGHT;
}

static void test_reading(void) {
    CHECK(reads("", 13, APPEARANCE_SYSTEM));
    CHECK(reads("# nothing\n", 13, APPEARANCE_SYSTEM));
    CHECK(reads("font_size = 8\nappearance = \"dark\"", 8, APPEARANCE_DARK));
    CHECK(reads("appearance = 'light'\r\nfont_size = 40.0\r\n", 40, APPEARANCE_LIGHT));
    CHECK(reads("font_size = 13.5\nappearance = \"system\"\n", 13.5, APPEARANCE_SYSTEM));
}

#define WRONG_SIZE "font_size has to be a number from 8 to 40\n"
#define WRONG_APPEARANCE "appearance has to be \"system\", \"light\" or \"dark\"\n"

static void test_problems(void) {
    // A wrong value leaves the old one, and a missing one gives the default.
    static const char *const sizes[] = {"7.9", "41", "\"13\"", "nan", "[13]", "true"};
    static const char *const appearances[] = {"\"blue\"", "1", "\"\"", "\"Dark\""};
    char text[64];

    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        snprintf(text, sizeof text, "# Mine\n\nfont_size = %s\n", sizes[i]);
        CHECK(complains(text, "line 3: " WRONG_SIZE, 20, APPEARANCE_SYSTEM));
    }

    for (size_t i = 0; i < sizeof appearances / sizeof *appearances; i++) {
        snprintf(text, sizeof text, "font_size = 30\r\nappearance = %s", appearances[i]);
        CHECK(complains(text, "line 2: " WRONG_APPEARANCE, 30, APPEARANCE_LIGHT));
    }

    CHECK(complains("appearance = \"dark\"\n[font_size]\na = 1", "line 2: " WRONG_SIZE, 20, APPEARANCE_DARK));
    CHECK(complains("font_size.a = 1", "line 1: " WRONG_SIZE, 20, APPEARANCE_SYSTEM));

    CHECK(complains("\nfontsize = 14", "line 2: there is no setting called “fontsize”\n", 13, APPEARANCE_SYSTEM));
    CHECK(complains("\nfonts = [\n1,\n]", "line 2: there is no setting called “fonts”\n", 13, APPEARANCE_SYSTEM));
    CHECK(complains("\n\na.b = 1", "line 3: there is no setting called “a”\n", 13, APPEARANCE_SYSTEM));
    CHECK(complains("font_size = 14\n[editor]\nfont_size = 15", "line 2: there is no setting called “editor”\n", 14,
                    APPEARANCE_SYSTEM));
    CHECK(complains("\n[[editor]]\na = 1\n[[editor]]", "line 2: there is no setting called “editor”\n", 13,
                    APPEARANCE_SYSTEM));

    CHECK(complains("font_size = 1\nappearance = 2\nx = 3\n",
                    "line 1: " WRONG_SIZE "line 2: " WRONG_APPEARANCE "line 3: there is no setting called “x”\n", 20,
                    APPEARANCE_LIGHT));

    CHECK(is_unreadable("appearance = \"dark\"\nfont_size =\n", "line 2"));
    CHECK(is_unreadable("font_size = 13\nfont_size = 14\n", "line 2"));
}

static bool becomes(const char *text, double value, const char *wanted) {
    Settings settings = {.view = {.font_size = (float)value}};
    SettingEdit edit;

    if (!settings_edit(text, strlen(text), SETTING_FONT_SIZE, &settings, &edit)) {
        return !wanted;
    }

    size_t length;
    char *edited = settings_edited(text, strlen(text), &edit, &length);
    bool same = wanted && strlen(wanted) == length && memcmp(edited, wanted, length) == 0;
    free(edited);

    return same;
}

static void test_editing(void) {
    CHECK(becomes("# Mine\nfont_size = 13 # big\nappearance = \"dark\"\n", 14, "# Mine\nfont_size = 14 # big\nappearance = \"dark\"\n"));
    CHECK(becomes("\"é\"='x'\n  \"font_size\"\t=+1_3.0e0", 9.5, "\"é\"='x'\n  \"font_size\"\t=9.5"));
    CHECK(becomes("a = \"\"\"\nfont_size = 13\n\"\"\"\nfont_size=13#\n", 20, "a = \"\"\"\nfont_size = 13\n\"\"\"\nfont_size=20#\n"));
    CHECK(becomes("font_size = 0xD\r\n#\r\n", 12, "font_size = 12\r\n#\r\n"));
    CHECK(becomes("font_size = 100\nother = 1\n", 14, "font_size = 14\nother = 1\n"));
    CHECK(becomes("font_size = 13", 14.1, "font_size = 14.1"));

    CHECK(becomes("", 14, "font_size = 14\n"));
    CHECK(becomes("# font_size = 13", 14, "# font_size = 13\nfont_size = 14\n"));
    CHECK(becomes("appearance = \"dark\"\r\n", 14, "appearance = \"dark\"\r\nfont_size = 14\r\n"));
    CHECK(becomes("[a]\nfont_size = 1\n", 14, "font_size = 14\n[a]\nfont_size = 1\n"));

    CHECK(becomes("# Mine", 13, "# Mine") && becomes("font_size = 14.0", 14, "font_size = 14.0"));

    CHECK(becomes("font_size = ", 14, NULL) && becomes("appearance = \"dark\nfont_size = 13", 14, NULL));
    CHECK(becomes("font_size = \"13\"", 14, NULL) && becomes("font_size = [\n13]", 14, NULL));
}

static bool takes_theme(const char *text, const char *name, const char *wanted) {
    Settings settings = settings_default();
    memset(settings.view.theme, 0, sizeof settings.view.theme);
    snprintf(settings.view.theme, sizeof settings.view.theme, "%s", name);
    SettingEdit edit;

    if (!settings_edit(text, strlen(text), SETTING_THEME, &settings, &edit)) {
        return !wanted;
    }

    size_t length;
    char *edited = settings_edited(text, strlen(text), &edit, &length);
    bool same = wanted && strlen(wanted) == length && memcmp(edited, wanted, length) == 0;
    free(edited);

    return same;
}

static void test_editing_text(void) {
    CHECK(takes_theme("theme = \"Swan\" # mine\nfont_size = 13\n", "Nord", "theme = \"Nord\" # mine\nfont_size = 13\n"));
    CHECK(takes_theme("theme='A \"b\" #'#c\n", "Nord", "theme=\"Nord\"#c\n"));
    CHECK(takes_theme("theme = \"a\\\"b\\\\\" # c", "Nord", "theme = \"Nord\" # c"));
    CHECK(takes_theme("theme = \"\"\"a\"b\"\"\"\"\" # c", "Nord", "theme = \"Nord\" # c"));
    CHECK(takes_theme("theme = '''\na\nb'''\n# c", "Nord", "theme = \"Nord\"\n# c"));
    CHECK(takes_theme("theme = \"\"\"\r\na\"\"\"\r\n", "Nord", "theme = \"Nord\"\r\n"));
    CHECK(takes_theme("theme = \"\" # c", "Nord", "theme = \"Nord\" # c"));
    CHECK(takes_theme("", "A \"b\" \\ é", "theme = \"A \\\"b\\\" \\\\ é\"\n"));
    CHECK(takes_theme("font_size = 13", "Nord", "font_size = 13\ntheme = \"Nord\"\n"));
    CHECK(takes_theme("# none", "Swan", "# none") && takes_theme("theme = 'Nord'", "Nord", "theme = 'Nord'"));
    CHECK(takes_theme("theme = 1", "Nord", NULL) && takes_theme("theme = \"Nord", "Nord", NULL));

    char name[THEME_MOST + 1] = "";
    char escaped[2 * THEME_MOST + 1] = "";
    char wanted[3 * THEME_MOST];

    for (int i = 0; i < THEME_MOST; i++) {
        name[i] = '"';
        memcpy(escaped + (ptrdiff_t)2 * i, "\\\"", 2);
    }

    snprintf(wanted, sizeof wanted, "theme = \"%s\"\r\n[a]\r\n", escaped);
    CHECK(takes_theme("[a]\r\n", name, wanted));
}

static void test_reading_text(void) {
    static const char *const wrong[] = {"1", "\"\"", "\"a\\nb\"", "\"\\u007F\"", "true"};
    Settings settings = settings_default();
    CHECK(strcmp(settings.view.theme, "Swan") == 0);
    problems[0] = 0;
    CHECK(settings_read("theme = 'Nord é'", 17, &settings, hear) && strcmp(settings.view.theme, "Nord é") == 0);

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        char text[64];
        int length = snprintf(text, sizeof text, "theme = %s", wrong[i]);
        problems[0] = 0;
        CHECK(settings_read(text, (size_t)length, &settings, hear) && strcmp(settings.view.theme, "Nord é") == 0);
        CHECK(strcmp(problems, "line 1: theme has to be text in quotes on one line, of up to 128 bytes\n") == 0);
    }
}

static void test_new_file(void) {
    char *text = settings_template();
    CHECK(reads(text, 13, APPEARANCE_SYSTEM));

    CHECK(strstr(text, "# font_size: The size of the text, from 8 to 40. The default is 13.\n"));
    CHECK(strstr(text, "# theme: The name of a theme. Your own are in ~/.swan/themes. The default is \"Swan\".\n"));
    CHECK(strstr(text, "# appearance: Light or dark colours. With \"system\", Swan follows the Mac. A theme that has "
                       "only one of them keeps it. It can be \"system\", \"light\" or \"dark\". The default is \"system\".\n"));

    for (const char *line = text; *line; line = strchr(line, '\n') + 1) {
        CHECK(line[0] == '#' && strchr(line, '\n'));
    }

    free(text);
}

int main(void) {
    test_reading();
    test_problems();
    test_editing();
    test_reading_text();
    test_editing_text();
    test_new_file();
    printf("settings: passed\n");
}
