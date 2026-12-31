#include "examples.h"

#include <limits.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <yyjson.h>

static const char *folder;
static char said[2048];

static void write_text(const char *name, const char *text) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = fopen(path, "wb");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static bool runs(const char *command) {
    FILE *program = popen(command, "r");
    CHECK(program);
    said[fread(said, 1, sizeof said - 1, program)] = 0;

    return pclose(program) == 0;
}

static bool makes(const char *names) {
    char here[PATH_MAX];
    char command[4 * PATH_MAX];
    CHECK(getcwd(here, sizeof here));
    snprintf(command, sizeof command, "cd '%s' && '%s/build/make_settings' generated %s 2>&1", folder, here, names);

    return runs(command);
}

static bool complains(const char *text, const char *wanted) {
    write_text("view.toml", text);

    if (makes("view.toml") || strncmp(said, wanted, strlen(wanted)) != 0) {
        fprintf(stderr, "said: %s", said);
        return false;
    }

    return true;
}

static bool has(const char *name, const char *wanted) {
    char path[PATH_MAX];
    size_t length;
    snprintf(path, sizeof path, "%s/generated/%s", folder, name);
    char *text = read_file(path, &length);
    bool found = strstr(text, wanted);
    free(text);

    return found;
}

static void test_problems(void) {
#define SIZE "[size]\nabout = \"A size.\"\n"
#define NUMBER SIZE "number = [1, 5]\n"
    static const Example wrong[] = {
        {NUMBER "default = 2\nlimit = 3\n", "view.toml:5: size: there is nothing called “limit”"},
        {"\n[size]\nnumber = [1, 5]\ndefault = 2\n", "view.toml:2: size: “about” is missing"},
        {"[size]\nabout = \"A size\"\nnumber = [1, 5]\ndefault = 2\n", "view.toml:2: size: “about” has to be"},
        {"[size]\nabout = \"One.\\nTwo.\"\nnumber = [1, 5]\ndefault = 2\n", "view.toml:2: size: “about” has to be"},
        {NUMBER, "view.toml:1: size: “default” is missing"},
        {NUMBER "default = 0.9\n", "view.toml:4: size: the default has to be a number within the limits"},
        {NUMBER "default = 6\n", "view.toml:4: size: the default has to be a number within the limits"},
        {NUMBER "default = \"2\"\n", "view.toml:4: size: the default has to be a number within the limits"},
        {NUMBER "default = nan\n", "view.toml:4: size: the default has to be a number within the limits"},
        {SIZE "default = 2\n", "view.toml:1: size: it needs “number”, “choices” or “text”"},
        {NUMBER "choices = [\"a\", \"b\"]\ndefault = 2\n", "view.toml:4: size: it has “number” already"},
        {SIZE "number = [5, 1]\ndefault = 2\n", "view.toml:3: size: “number” has to be the least and the most"},
        {SIZE "number = [1]\ndefault = 2\n", "view.toml:3: size: “number” has to be the least and the most"},
        {SIZE "choices = [\"a\", \"b\"]\ndefault = \"c\"\n", "view.toml:4: size: the default has to be one of"},
        {SIZE "choices = [\"a\", \"b\"]\ndefault = 0\n", "view.toml:4: size: the default has to be one of"},
        {SIZE "choices = [\"a\"]\ndefault = \"a\"\n", "view.toml:3: size: “choices” has to be two words or more"},
        {SIZE "choices = [\"a\", \"B\"]\ndefault = \"a\"\n", "view.toml:3: size: a choice has to be a word"},
        {SIZE "choices = [\"a\", \"a\"]\ndefault = \"a\"\n", "view.toml:3: size: “a” is there twice"},
        {SIZE "text = 129\ndefault = \"a\"\n", "view.toml:3: size: “text” has to be the most bytes, up to 128"},
        {SIZE "text = 0\ndefault = \"a\"\n", "view.toml:3: size: “text” has to be the most bytes"},
        {SIZE "text = 4\ndefault = \"abcde\"\n", "view.toml:4: size: the default has to be text on one line"},
        {SIZE "text = 4\ndefault = \"\"\n", "view.toml:4: size: the default has to be text on one line"},
        {SIZE "text = 4\ndefault = \"a\\n\"\n", "view.toml:4: size: the default has to be text on one line"},
        {SIZE "text = 4\ndefault = 1\n", "view.toml:4: size: the default has to be text on one line"},
        {"size = 1\n", "view.toml:1: size: a setting has to be a table"},
        {"\n[tab-width]\n", "view.toml:2: “tab-width” can't be the name of a setting"},
        {NUMBER "default =\n", "view.toml:4: "},
        {"# nothing\n", "view.toml:1: it has no settings"},
    };

    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        CHECK(complains(wrong[i].first, wrong[i].second));
    }

    write_text("view.toml", NUMBER "default = 2\n");
    write_text("editor.toml", "\n" NUMBER "default = 2\n");
    CHECK(!makes("editor.toml view.toml") && strstr(said, "view.toml:1: size is in editor.toml:2 already"));
    CHECK(!makes("missing.toml") && strstr(said, "missing.toml:1: "));
    CHECK(!makes("generated") && strstr(said, "the name of the file has to be"));
}

static void test_two_parts(void) {
    write_text("editor.toml", "[line_gap]\nabout = \"How \\\"far\\\" lines are apart.\"\nnumber = [-0.5, 1000000]\n"
                              "default = 0.1\n");
    write_text("view.toml", "[cursor_style]\nabout = \"How the cursor looks.\"\nchoices = [\"thin-line\", \"block\"]\n"
                            "default = \"block\"\n\n" NUMBER "default = 5\n"
                            "[label]\nabout = \"What it says.\"\ntext = 20\ndefault = \"A \\\"b\\\"\"\n");
    CHECK(makes("editor.toml view.toml") && !*said);
    CHECK(has("editor_settings.h", "float line_gap;") && !has("editor_settings.h", "size"));
    CHECK(has("editor_settings.h", "#define LINE_GAP_LEAST -0.5f\n#define LINE_GAP_MOST 1000000.0f\n"));
    CHECK(has("view_settings.h", "CursorStyleSetting cursor_style;") && has("view_settings.h", "float size;"));
    CHECK(has("settings_table.h", "# line_gap: How \\\"far\\\" lines are apart, from -0.5 to 1000000. "
                                  "The default is 0.1.\\n"));
    CHECK(has("settings_table.h", "# cursor_style: How the cursor looks. It can be \\\"thin-line\\\" or \\\"block\\\". "
                                  "The default is \\\"block\\\".\\n"));

    CHECK(has("view_settings.h", "char label[LABEL_MOST + 1];") && has("view_settings.h", "#define LABEL_MOST 20\n"));
    CHECK(has("view_settings.h", "#define LABEL_DEFAULT \"A \\\"b\\\"\"\n"));
    CHECK(has("settings_table.h", "\"text in quotes on one line, of up to 20 bytes\""));

    char command[3 * PATH_MAX];
    write_text("use.c", "#include \"generated/settings_table.h\"\n"
                        "_Static_assert(CURSOR_STYLE_THIN_LINE == 0 && SETTING_COUNT == 4, \"\");\n"
                        "const void *used[] = {settings_table, &default_settings, settings_comments};\n");
    snprintf(command, sizeof command, "clang -std=c17 -Wall -Wextra -Werror -fsyntax-only -Isrc -I'%s' '%s/use.c' 2>&1",
             folder, folder);

    if (!runs(command)) {
        fprintf(stderr, "%s", said);
        CHECK(false);
    }

    char path[PATH_MAX];
    size_t length;
    snprintf(path, sizeof path, "%s/generated/settings.schema.json", folder);
    char *text = read_file(path, &length);
    yyjson_doc *schema = yyjson_read(text, length, 0);
    yyjson_val *known = yyjson_obj_get(yyjson_doc_get_root(schema), "properties");
    CHECK(yyjson_obj_size(known) == 4);
    yyjson_val *gap = yyjson_obj_get(known, "line_gap");
    CHECK(yyjson_equals_str(yyjson_obj_get(gap, "description"), "How \"far\" lines are apart, from -0.5 to 1000000."));
    CHECK(yyjson_arr_size(yyjson_obj_get(gap, "type")) == 2);
    CHECK(yyjson_get_num(yyjson_obj_get(gap, "minimum")) == -0.5);
    CHECK(yyjson_get_num(yyjson_obj_get(gap, "default")) == 0.1);
    yyjson_val *style = yyjson_obj_get(known, "cursor_style");
    CHECK(yyjson_arr_size(yyjson_obj_get(style, "enum")) == 2);
    CHECK(yyjson_equals_str(yyjson_obj_get(style, "default"), "block"));
    yyjson_val *label = yyjson_obj_get(known, "label");
    CHECK(yyjson_get_num(yyjson_obj_get(label, "maxLength")) == 20);
    CHECK(yyjson_equals_str(yyjson_obj_get(label, "default"), "A \"b\""));
    yyjson_doc_free(schema);
    free(text);
}

int main(int count, char **arguments) {
    CHECK(count == 2);
    folder = arguments[1];
    char generated[PATH_MAX];
    snprintf(generated, sizeof generated, "%s/generated", folder);
    CHECK(mkdir(generated, 0755) == 0);
    test_problems();
    test_two_parts();
    printf("make_settings: passed\n");
}
