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

static bool read_text(toml_datum_t given, char *place, size_t size) {
    if (given.type != TOML_STRING || given.u.str.len < 1 || (size_t)given.u.str.len >= size) {
        return false;
    }

    for (int i = 0; i < given.u.str.len; i++) {
        unsigned char c = (unsigned char)given.u.s[i];

        if (c < ' ' || c == 0x7F) {
            return false;
        }
    }

    memset(place, 0, size);
    memcpy(place, given.u.s, (size_t)given.u.str.len);

    return true;
}

static bool read_value(const Setting *setting, toml_datum_t given, Settings *settings) {
    void *place = (char *)settings + setting->place;

    if (setting->kind == SETTING_TEXT) {
        return read_text(given, place, setting->size);
    }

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

bool settings_same(SettingId id, const Settings *one, const Settings *other) {
    const Setting *setting = &settings_table[id];

    return memcmp((const char *)one + setting->place, (const char *)other + setting->place, setting->size) == 0;
}

void settings_copy(SettingId id, const Settings *from, Settings *to) {
    const Setting *setting = &settings_table[id];
    memcpy((char *)to + setting->place, (const char *)from + setting->place, setting->size);
}

static bool gives(const char *text, size_t length, const SettingEdit *edit, SettingId id, const Settings *wanted) {
    size_t new_length;
    char *edited = settings_edited(text, length, edit, &new_length);
    toml_result_t result = parse(edited, new_length);
    Settings read;
    bool right = result.ok && read_value(&settings_table[id], toml_get(result.toptab, settings_table[id].name), &read) &&
                 settings_same(id, &read, wanted);
    toml_free(result);
    free(edited);

    return right;
}

static bool in_number(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c && strchr("+-._", c));
}

// The parser's place of a string is after its quotes, and after a line break that follows three of them.
static size_t string_start(const char *text, size_t offset) {
    offset -= offset > 0 && text[offset - 1] == '\n';
    offset -= offset > 0 && text[offset - 1] == '\r';
    char quote = offset > 0 ? text[offset - 1] : 0;

    while (offset > 0 && text[offset - 1] == quote) {
        offset--;
    }

    return offset;
}

static size_t string_end(const char *text, size_t length, size_t start) {
    if (start == length) {
        return length;
    }

    char quote = text[start];
    size_t quotes = length - start >= 3 && text[start + 1] == quote && text[start + 2] == quote ? 3 : 1;
    size_t closing = 0;
    size_t i = start + quotes;

    while (i < length && closing < quotes) {
        closing = text[i] == quote ? closing + 1 : 0;
        i += quote == '"' && text[i] == '\\' ? 2 : 1;
    }

    // A string in three quotes can end with two of its own.
    for (int own = 0; quotes == 3 && own < 2 && i < length && text[i] == quote; own++) {
        i++;
    }

    return i < length ? i : length;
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

static void find_value(const char *text, size_t length, toml_datum_t value, SettingEdit *edit) {
    size_t offset = offset_of(text, length, value);

    if (value.type == TOML_STRING) {
        edit->start = string_start(text, offset);
        edit->end = string_end(text, length, edit->start);
        return;
    }

    edit->start = offset;
    edit->end = offset;

    while (edit->end < length && in_number(text[edit->end])) {
        edit->end++;
    }
}

static void write_value(const Setting *setting, const Settings *settings, char written[SETTING_VALUE_LIMIT]) {
    const char *place = (const char *)settings + setting->place;
    const char *text = place;

    if (setting->kind == SETTING_NUMBER) {
        snprintf(written, SETTING_VALUE_LIMIT, "%g", (double)*(const float *)(const void *)place);
        return;
    }

    if (setting->kind == SETTING_CHOICE) {
        int choice;
        memcpy(&choice, place, sizeof choice);
        text = setting->choices[choice];
    }

    *written++ = '"';

    for (; *text; text++) {
        if (*text == '"' || *text == '\\') {
            *written++ = '\\';
        }

        *written++ = *text;
    }

    memcpy(written, "\"", 2);
}

static bool add_line(const char *text, size_t length, SettingId id, const Settings *wanted, SettingEdit *edit) {
    const char *name = settings_table[id].name;
    const char *first = memchr(text, '\n', length);
    const char *newline = first && first > text && first[-1] == '\r' ? "\r\n" : "\n";
    bool ends = length == 0 || text[length - 1] == '\n';
    char value[sizeof edit->text];
    write_value(&settings_table[id], wanted, value);
    *edit = (SettingEdit){.start = length, .end = length};
    snprintf(edit->text, sizeof edit->text, "%s%s = %s%s", ends ? "" : newline, name, value, newline);

    if (gives(text, length, edit, id, wanted)) {
        return true;
    }

    // At the end, the line would belong to the last table.
    *edit = (SettingEdit){0};
    snprintf(edit->text, sizeof edit->text, "%s = %s%s", name, value, newline);

    return gives(text, length, edit, id, wanted);
}

static bool same_kind(const Setting *setting, toml_datum_t given) {
    return setting->kind == SETTING_NUMBER ? !isnan(number_in(given)) : given.type == TOML_STRING;
}

bool settings_edit(const char *text, size_t length, SettingId id, const Settings *wanted, SettingEdit *edit) {
    const Setting *setting = &settings_table[id];
    toml_result_t result = parse(text, length);
    toml_datum_t given = result.ok ? toml_get(result.toptab, setting->name) : (toml_datum_t){0};
    bool missing = given.type == TOML_UNKNOWN;
    bool possible = result.ok && (missing || same_kind(setting, given));
    Settings read = settings_default();
    bool same = possible && (missing || read_value(setting, given, &read)) && settings_same(id, &read, wanted);
    toml_free(result);
    *edit = (SettingEdit){0};

    if (!possible || same) {
        return possible;
    }

    if (missing) {
        return add_line(text, length, id, wanted, edit);
    }

    find_value(text, length, given, edit);
    write_value(setting, wanted, edit->text);

    return gives(text, length, edit, id, wanted);
}

void settings_value(const char *text, size_t length, SettingId id, char value[SETTING_VALUE_LIMIT]) {
    toml_result_t result = parse(text, length);
    toml_datum_t given = result.ok ? toml_get(result.toptab, settings_table[id].name) : (toml_datum_t){0};
    SettingEdit found = {0};

    if (result.ok && same_kind(&settings_table[id], given)) {
        find_value(text, length, given, &found);
    }

    toml_free(result);
    snprintf(value, SETTING_VALUE_LIMIT, "%.*s", (int)(found.end - found.start), text + found.start);
}

char *settings_template(void) {
    return duplicate(settings_comments);
}
