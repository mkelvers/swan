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

static ThemeFile own;
static ThemeFile used;

// `name` is NULL to ask about the section itself.
static bool is_known(const char *section, const char *name) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        if (strcmp(colors[i].section, section) == 0 && (!name || strcmp(colors[i].name, name) == 0)) {
            return true;
        }
    }

    return false;
}

typedef struct {
    const char *mode;
    const char *section;
    const char *name;
} Part;

// The line is 0 if there is none to point at.
static bool complain(char problem[ERROR_LIMIT], int line, Part part, const char *what) {
    char number[32] = "";

    if (line > 0) {
        snprintf(number, sizeof number, "line %d: ", line);
    }

    snprintf(problem, ERROR_LIMIT, "%s“%.40s%s%.40s%s%.60s” %s", number, part.mode, *part.section ? "." : "",
             part.section, *part.name ? "." : "", part.name, what);

    return false;
}

static bool check_names(toml_datum_t sections, const char *mode, char problem[ERROR_LIMIT]) {
    for (int i = 0; i < sections.u.tab.size; i++) {
        const char *section = sections.u.tab.key[i];
        toml_datum_t values = sections.u.tab.value[i];

        if (!is_known(section, NULL)) {
            return complain(problem, values.lineno, (Part){mode, section, ""}, "isn't a section of a theme");
        }

        if (values.type != TOML_TABLE) {
            return complain(problem, values.lineno, (Part){mode, section, ""}, "has to be a section");
        }

        for (int j = 0; j < values.u.tab.size; j++) {
            const char *name = values.u.tab.key[j];

            if (!is_known(section, name)) {
                return complain(problem, values.u.tab.value[j].lineno, (Part){mode, section, name},
                                "isn't the name of a colour");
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

// What is missing stays as it is, unless all of it is needed.
static bool read_colors(toml_datum_t sections, const char *mode, bool all, Theme *theme, char problem[ERROR_LIMIT]) {
    for (size_t i = 0; i < COLOR_COUNT; i++) {
        const Color *color = &colors[i];
        Part part = {mode, color->section, color->name};
        toml_datum_t value = toml_get(toml_get(sections, color->section), color->name);

        if (value.type == TOML_UNKNOWN && !all) {
            continue;
        }

        if (value.type == TOML_UNKNOWN) {
            return complain(problem, sections.lineno, part, "is missing");
        }

        if (!read_color(value, (uint32_t *)((char *)theme + color->offset))) {
            return complain(problem, value.lineno, part,
                            "has to be a colour such as \"#0B0B0E\", or \"#F1F1F433\" with opacity");
        }
    }

    return true;
}

static bool read_mode(toml_datum_t sections, const char *mode, const Theme *standard, Theme *theme,
                      char problem[ERROR_LIMIT]) {
    if (sections.type != TOML_TABLE) {
        return complain(problem, sections.lineno, (Part){mode, "", ""}, "has to be a section");
    }

    if (standard) {
        *theme = *standard;
    }

    return check_names(sections, mode, problem) && read_colors(sections, mode, !standard, theme, problem);
}

static bool read_name(toml_datum_t given, char name[THEME_MOST + 1], char problem[ERROR_LIMIT]) {
    int length = given.type == TOML_STRING ? given.u.str.len : 0;
    bool blank = true;
    bool right = length <= THEME_MOST;

    for (int i = 0; right && i < length; i++) {
        unsigned char c = (unsigned char)given.u.s[i];
        blank = blank && c == ' ';
        right = c >= ' ' && c != 0x7F;
    }

    if (given.type == TOML_UNKNOWN) {
        return complain(problem, 0, (Part){"name", "", ""}, "is missing");
    }

    if (!right || blank) {
        snprintf(problem, ERROR_LIMIT, "line %d: “name” has to be text in quotes on one line, of up to %d bytes",
                 given.lineno, THEME_MOST);
        return false;
    }

    memcpy(name, given.u.s, (size_t)length);

    return true;
}

static bool read_file(toml_datum_t text, const ThemeFile *standard, ThemeFile *file, char problem[ERROR_LIMIT]) {
    for (int i = 0; i < text.u.tab.size; i++) {
        const char *key = text.u.tab.key[i];

        if (strcmp(key, "name") != 0 && strcmp(key, "dark") != 0 && strcmp(key, "light") != 0) {
            return complain(problem, text.u.tab.value[i].lineno, (Part){key, "", ""}, "isn't a part of a theme");
        }
    }

    toml_datum_t dark = toml_get(text, "dark");
    toml_datum_t light = toml_get(text, "light");
    file->has_dark = dark.type != TOML_UNKNOWN;
    file->has_light = light.type != TOML_UNKNOWN;

    if (!read_name(toml_get(text, "name"), file->name, problem)) {
        return false;
    }

    if (!standard ? !file->has_dark || !file->has_light : !file->has_dark && !file->has_light) {
        snprintf(problem, ERROR_LIMIT, "it needs [dark] %s [light]", standard ? "or" : "and");
        return false;
    }

    if ((file->has_dark && !read_mode(dark, "dark", standard ? &standard->dark : NULL, &file->dark, problem)) ||
        (file->has_light && !read_mode(light, "light", standard ? &standard->light : NULL, &file->light, problem))) {
        return false;
    }

    file->dark = file->has_dark ? file->dark : file->light;
    file->light = file->has_light ? file->light : file->dark;

    return true;
}

bool theme_read(const char *text, size_t length, const ThemeFile *standard, ThemeFile *file,
                char problem[ERROR_LIMIT]) {
    toml_result_t result = toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);
    ThemeFile read = {0};

    if (!result.ok) {
        int line;
        int start = 0;

        if (sscanf(result.errmsg, "(line %d) %n", &line, &start) == 1 && start > 0) {
            snprintf(problem, ERROR_LIMIT, "line %d: %s", line, result.errmsg + start);
        } else {
            snprintf(problem, ERROR_LIMIT, "%s", result.errmsg);
        }
    }

    bool right = result.ok && read_file(result.toptab, standard, &read, problem);
    toml_free(result);

    if (right) {
        *file = read;
    }

    return right;
}

void start_themes(void) {
    char *path = platform_resource("themes/swan.toml");
    char *text = NULL;
    size_t length;
    FileStamp stamp;
    char problem[ERROR_LIMIT];

    if (!platform_read(path, &text, &length, &stamp, problem) || !theme_read(text, length, NULL, &own, problem)) {
        platform_broken(path, problem);
    }

    use_theme(&own);
    free(text);
    free(path);
}

const ThemeFile *own_theme(void) {
    return &own;
}

void use_theme(const ThemeFile *file) {
    used = *file;
}

const Theme *theme_for(bool dark) {
    return dark ? &used.dark : &used.light;
}
