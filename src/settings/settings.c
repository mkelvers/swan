#include "settings.h"

#include "editor/text/allocate.h"
#include "generated/settings_table.h"
#include "platform/platform.h"

#include <math.h>
#include <stdint.h>
#include <tomlc17.h>

Settings settings_default(void) {
    return default_settings;
}

static toml_result_t parse(const char *text, size_t length) {
    return toml_parse(text, length < INT32_MAX ? (int)length : INT32_MAX);
}

static double number_in(toml_datum_t value) {
    return value.type == TOML_INT64 ? (double)value.u.int64 : value.type == TOML_FP64 ? value.u.fp64 : (double)NAN;
}

static bool read_value(const Setting *setting, toml_datum_t given, Settings *settings) {
    void *place = (char *)settings + setting->place;

    if (setting->kind == SETTING_NUMBER) {
        double number = number_in(given);
        bool right = number >= setting->least && number <= setting->most;

        if (right) {
            *(float *)place = (float)number;
        }

        return right;
    }

    for (int i = 0; given.type == TOML_STRING && setting->choices[i]; i++) {
        if (strcmp(setting->choices[i], given.u.s) == 0) {
            memcpy(place, &i, sizeof i);
            return true;
        }
    }

    return false;
}

static int find_setting(const char *name) {
    int i = 0;

    while (i < SETTING_COUNT && strcmp(settings_table[i].name, name) != 0) {
        i++;
    }

    return i;
}

bool settings_read(const char *text, size_t length, Settings *settings, void (*report)(const char *problem)) {
    toml_result_t result = parse(text, length);
    Settings read = settings_default();
    char problem[ERROR_LIMIT];

    if (!result.ok) {
        int line;
        int start = 0;

        // The parser begins its messages with "(line 2) ".
        if (sscanf(result.errmsg, "(line %d) %n", &line, &start) == 1 && start > 0) {
            snprintf(problem, sizeof problem, "line %d: %s", line, result.errmsg + start);
            report(problem);
        } else {
            report(result.errmsg);
        }

        toml_free(result);
        return false;
    }

    for (int i = 0; i < result.toptab.u.tab.size; i++) {
        const char *name = result.toptab.u.tab.key[i];
        toml_datum_t given = result.toptab.u.tab.value[i];
        int found = find_setting(name);

        if (found == SETTING_COUNT) {
            snprintf(problem, sizeof problem, "line %d: there is no setting called “%.100s”", given.lineno, name);
            report(problem);
            continue;
        }

        const Setting *setting = &settings_table[found];

        if (!read_value(setting, given, &read)) {
            memcpy((char *)&read + setting->place, (const char *)settings + setting->place, setting->size);
            snprintf(problem, sizeof problem, "line %d: %s has to be %s", given.lineno, name, setting->wanted);
            report(problem);
        }
    }

    toml_free(result);
    *settings = read;

    return true;
}

char *settings_edited(const char *text, size_t length, const SettingEdit *edit, size_t *new_length) {
    size_t added = strlen(edit->text);
    size_t rest = length - edit->end;
    char *edited = allocate(edit->start + added + rest);
    memcpy(edited, text, edit->start);
    memcpy(edited + edit->start, edit->text, added);
    memcpy(edited + edit->start + added, text + edit->end, rest);
    *new_length = edit->start + added + rest;

    return edited;
}

static bool gives(const char *text, size_t length, const SettingEdit *edit, const char *name, double value) {
    size_t new_length;
    char *edited = settings_edited(text, length, edit, &new_length);
    toml_result_t result = parse(edited, new_length);
    bool right = result.ok && number_in(toml_get(result.toptab, name)) == value;
    toml_free(result);
    free(edited);

    return right;
}

static bool in_number(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c && strchr("+-._", c));
}

static size_t offset_of(const char *text, size_t length, toml_datum_t value) {
    size_t offset = 0;

    for (int line = 1; line < value.lineno; line++) {
        const char *end = memchr(text + offset, '\n', length - offset);
        offset = end ? (size_t)(end - text) + 1 : length;
    }

    offset += (size_t)value.colno - 1;

    return offset < length ? offset : length;
}

static bool add_line(const char *text, size_t length, const char *name, double value, SettingEdit *edit) {
    const char *first = memchr(text, '\n', length);
    const char *newline = first && first > text && first[-1] == '\r' ? "\r\n" : "\n";
    bool ends = length == 0 || text[length - 1] == '\n';
    *edit = (SettingEdit){.start = length, .end = length};
    snprintf(edit->text, sizeof edit->text, "%s%s = %g%s", ends ? "" : newline, name, value, newline);

    if (gives(text, length, edit, name, value)) {
        return true;
    }

    // At the end, the line would belong to the last table.
    *edit = (SettingEdit){0};
    snprintf(edit->text, sizeof edit->text, "%s = %g%s", name, value, newline);

    return gives(text, length, edit, name, value);
}

bool settings_edit(const char *text, size_t length, SettingId id, double value, SettingEdit *edit) {
    const Setting *setting = &settings_table[id];
    toml_result_t result = parse(text, length);
    toml_datum_t given = result.ok ? toml_get(result.toptab, setting->name) : (toml_datum_t){0};
    bool parses = result.ok;
    double number = given.type == TOML_UNKNOWN ? setting->initial : number_in(given);
    toml_free(result);
    *edit = (SettingEdit){0};
    // Compares with the value as it will be written.
    char written[32];
    snprintf(written, sizeof written, "%g", value);
    value = strtod(written, NULL);

    if (!parses || isnan(number)) {
        return false;
    }

    if (number == value) {
        return true;
    }

    if (given.type == TOML_UNKNOWN) {
        return add_line(text, length, setting->name, value, edit);
    }

    edit->start = offset_of(text, length, given);
    edit->end = edit->start;

    while (edit->end < length && in_number(text[edit->end])) {
        edit->end++;
    }

    snprintf(edit->text, sizeof edit->text, "%s", written);

    return gives(text, length, edit, setting->name, value);
}

char *settings_template(void) {
    return duplicate(settings_comments);
}
