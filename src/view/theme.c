#include "theme.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tomlc17.h>

// Swan's own grammar for C can't parse an index inside offsetof.
#define OFFSET_IN(list, index) (offsetof(Theme, list) + (index) * sizeof(uint32_t))

typedef struct {
    const char *table; // Empty for the colours that aren't in one.
    const char *name;
    size_t offset;
} Color;

static const Color colors[] = {
    {"", "background", offsetof(Theme, background)},
    {"", "raised", offsetof(Theme, raised)},
    {"", "title_bar", offsetof(Theme, title_bar)},
    {"", "border", offsetof(Theme, border)},
    {"", "text", offsetof(Theme, text)},
    {"", "muted", offsetof(Theme, muted)},
    {"", "file", offsetof(Theme, file)},
    {"", "accent", offsetof(Theme, accent)},
    {"", "danger", offsetof(Theme, danger)},
    {"", "warning", offsetof(Theme, warning)},
    {"", "added", offsetof(Theme, added)},
    {"", "changed", offsetof(Theme, changed)},
    {"", "current_line", offsetof(Theme, current_line)},
    {"", "selection", offsetof(Theme, selection)},
    {"", "use", offsetof(Theme, use)},
    {"", "match", offsetof(Theme, match)},
    {"", "link", offsetof(Theme, link)},
    {"", "scrollbar", offsetof(Theme, scrollbar)},
    {"code", "text", OFFSET_IN(kinds, KIND_TEXT)},
    {"code", "keyword", OFFSET_IN(kinds, KIND_KEYWORD)},
    {"code", "string", OFFSET_IN(kinds, KIND_STRING)},
    {"code", "comment", OFFSET_IN(kinds, KIND_COMMENT)},
    {"code", "number", OFFSET_IN(kinds, KIND_NUMBER)},
    {"code", "function", OFFSET_IN(kinds, KIND_FUNCTION)},
    {"code", "type", OFFSET_IN(kinds, KIND_TYPE)},
    {"code", "constant", OFFSET_IN(kinds, KIND_CONSTANT)},
    {"code", "punctuation", OFFSET_IN(kinds, KIND_PUNCTUATION)},
    {"swan", "lightest", OFFSET_IN(swan, 0)},
    {"swan", "middle", OFFSET_IN(swan, 1)},
    {"swan", "darkest", OFFSET_IN(swan, 2)},
};
enum { COLOR_COUNT = sizeof colors / sizeof *colors };
static_assert(COLOR_COUNT == sizeof(Theme) / sizeof(uint32_t), "every colour in a theme needs a name");

static Theme dark_theme;
static Theme light_theme;

static bool is_table(const char *name) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        if (*name && strcmp(colors[i].table, name) == 0) {
            return true;
        }
    }

    return false;
}

static bool is_color(const char *table, const char *name) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        if (strcmp(colors[i].table, table) == 0 && strcmp(colors[i].name, name) == 0) {
            return true;
        }
    }

    return false;
}

// The line is 0 if there is none to point at.
static bool complain(char problem[ERROR_LIMIT], int line, const char *table, const char *name, const char *what) {
    char place[32] = "";

    if (line > 0) {
        snprintf(place, sizeof place, "line %d: ", line);
    }

    snprintf(problem, ERROR_LIMIT, "%s“%.40s%s%.80s” %s", place, table, *table ? "." : "", name, what);

    return false;
}

static bool check_names(toml_datum_t values, const char *table, char problem[ERROR_LIMIT]) {
    for (int i = 0; i < values.u.tab.size; i++) {
        const char *name = values.u.tab.key[i];
        toml_datum_t value = values.u.tab.value[i];

        if (!*table && value.type == TOML_TABLE && is_table(name)) {
            if (!check_names(value, name, problem)) {
                return false;
            }
        } else if (!is_color(table, name)) {
            return complain(problem, value.lineno, table, name, "isn't the name of a colour");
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

static bool read_colors(toml_datum_t values, Theme *theme, char problem[ERROR_LIMIT]) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        const Color *color = &colors[i];
        toml_datum_t table = *color->table ? toml_get(values, color->table) : values;
        toml_datum_t value = toml_get(table, color->name);

        if (value.type == TOML_UNKNOWN) {
            return complain(problem, *color->table ? table.lineno : 0, color->table, color->name, "is missing");
        }

        if (!read_color(value, (uint32_t *)((char *)theme + color->offset))) {
            return complain(problem, value.lineno, color->table, color->name,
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

    bool right = result.ok && check_names(result.toptab, "", problem) && read_colors(result.toptab, &read, problem);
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
        fprintf(stderr, "swan: can't draw: %s: %s\n", path, problem);
        abort();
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
