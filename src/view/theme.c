#include "theme.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tomlc17.h>

// The usual offsetof(Theme, list[index]) is an error in Swan's own grammar for C.
#define OFFSET_IN(list, index) (offsetof(Theme, list) + (index) * sizeof(uint32_t))

typedef struct {
    const char *section;
    const char *name;
    size_t offset;
} Color;

#define COLOR(section, name) {section, #name, offsetof(Theme, name)}

static const Color colors[] = {
    COLOR("window", background),
    COLOR("window", panel),
    COLOR("window", title_bar),
    COLOR("window", border),
    COLOR("window", accent),
    COLOR("window", scrollbar),
    {"text", "normal", offsetof(Theme, text)},
    COLOR("text", muted),
    COLOR("text", file_name),
    COLOR("text", link),
    COLOR("editor", current_line),
    COLOR("editor", selection),
    COLOR("editor", same_name),
    COLOR("editor", search_result),
    COLOR("problems", error),
    COLOR("problems", warning),
    COLOR("changes", added),
    COLOR("changes", changed),
    COLOR("changes", deleted),
    {"code", "text", OFFSET_IN(kinds, KIND_TEXT)},
    {"code", "keyword", OFFSET_IN(kinds, KIND_KEYWORD)},
    {"code", "string", OFFSET_IN(kinds, KIND_STRING)},
    {"code", "comment", OFFSET_IN(kinds, KIND_COMMENT)},
    {"code", "number", OFFSET_IN(kinds, KIND_NUMBER)},
    {"code", "function", OFFSET_IN(kinds, KIND_FUNCTION)},
    {"code", "type", OFFSET_IN(kinds, KIND_TYPE)},
    {"code", "constant", OFFSET_IN(kinds, KIND_CONSTANT)},
    {"code", "punctuation", OFFSET_IN(kinds, KIND_PUNCTUATION)},
    {"logo", "light", OFFSET_IN(logo, 0)},
    {"logo", "middle", OFFSET_IN(logo, 1)},
    {"logo", "dark", OFFSET_IN(logo, 2)},
};
enum { COLOR_COUNT = sizeof colors / sizeof *colors };
static_assert(COLOR_COUNT == sizeof(Theme) / sizeof(uint32_t), "every colour in a theme needs a name");

static Theme dark_theme;
static Theme light_theme;

// `name` is NULL to ask about the section itself.
static bool is_known(const char *section, const char *name) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        if (strcmp(colors[i].section, section) == 0 && (!name || strcmp(colors[i].name, name) == 0)) {
            return true;
        }
    }

    return false;
}

// The line is 0 if there is none to point at. Always returns false.
static bool complain(char problem[ERROR_LIMIT], int line, const char *section, const char *name, const char *what) {
    char place[32] = "";

    if (line > 0) {
        snprintf(place, sizeof place, "line %d: ", line);
    }

    snprintf(problem, ERROR_LIMIT, "%s“%.40s%s%.80s” %s", place, section, *name ? "." : "", name, what);

    return false;
}

static bool check_names(toml_datum_t sections, char problem[ERROR_LIMIT]) {
    for (int i = 0; i < sections.u.tab.size; i++) {
        const char *section = sections.u.tab.key[i];
        toml_datum_t values = sections.u.tab.value[i];

        if (!is_known(section, NULL)) {
            return complain(problem, values.lineno, section, "", "isn't a section of a theme");
        }

        if (values.type != TOML_TABLE) {
            return complain(problem, values.lineno, section, "", "has to be a section");
        }

        for (int j = 0; j < values.u.tab.size; j++) {
            const char *name = values.u.tab.key[j];

            if (!is_known(section, name)) {
                return complain(problem, values.u.tab.value[j].lineno, section, name, "isn't the name of a colour");
            }
        }
    }

    return true;
}

static bool read_color(toml_datum_t value, uint32_t *color) {
    if (value.type != TOML_STRING || value.u.s[0] != '#' || (value.u.str.len != 7 && value.u.str.len != 9)) {
        return false;
    }

    const char *digits = value.u.s + 1;
    size_t count = (size_t)value.u.str.len - 1;

    if (strspn(digits, "0123456789abcdefABCDEF") != count) {
        return false;
    }

    uint32_t number = (uint32_t)strtoul(digits, NULL, 16);
    *color = count == 8 ? number : number << 8 | 0xFF;

    return true;
}

static bool read_colors(toml_datum_t sections, Theme *theme, char problem[ERROR_LIMIT]) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        const Color *color = &colors[i];
        toml_datum_t section = toml_get(sections, color->section);
        toml_datum_t value = toml_get(section, color->name);

        if (value.type == TOML_UNKNOWN) {
            return complain(problem, section.lineno, color->section, color->name, "is missing");
        }

        if (!read_color(value, (uint32_t *)((char *)theme + color->offset))) {
            return complain(problem, value.lineno, color->section, color->name,
                            "has to be a colour such as \"#0B0B0E\", or \"#F1F1F433\" with opacity");
        }
    }

    return true;
}

bool theme_read(const char *text, size_t length, Theme *theme, char problem[ERROR_LIMIT]) {
    toml_result_t result = toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);
    Theme read;

    if (!result.ok) {
        snprintf(problem, ERROR_LIMIT, "%s", result.errmsg);
    }

    bool right = result.ok && check_names(result.toptab, problem) && read_colors(result.toptab, &read, problem);
    toml_free(result);

    if (right) {
        *theme = read;
    }

    return right;
}

static void load(const char *name, Theme *theme) {
    char *path = platform_resource(name);
    char *text = NULL;
    size_t length;
    FileStamp stamp;
    char problem[ERROR_LIMIT];

    if (!platform_read(path, &text, &length, &stamp, problem) || !theme_read(text, length, theme, problem)) {
        platform_broken(path, problem);
    }

    free(text);
    free(path);
}

void start_themes(void) {
    load("themes/dark.toml", &dark_theme);
    load("themes/light.toml", &light_theme);
}

const Theme *theme_for(bool dark) {
    return dark ? &dark_theme : &light_theme;
}
