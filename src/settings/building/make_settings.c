#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tomlc17.h>

enum { SETTING_LIMIT = 256, TEXT_LIMIT = 128 };

typedef enum { NUMBER, CHOICE, TEXT } Kind;
typedef struct {
    const char *file;
    char part[64];
    const char *name;
    int line;
    const char *about;
    Kind kind;
    double least;
    double most;
    toml_datum_t choices;
    toml_datum_t standard;
} Setting;

static Setting settings[SETTING_LIMIT];
static size_t setting_count;
static const char *output;

__attribute__((noreturn, format(printf, 3, 4))) static void fail(const char *file, int line, const char *format, ...) {
    va_list values;
    va_start(values, format);
    fprintf(stderr, "%s:%d: ", file, line);
    vfprintf(stderr, format, values);
    fputc('\n', stderr);
    va_end(values);
    exit(1);
}

// The name becomes a constant in C, and with capital letters two names could give the same one.
static bool is_name(const char *text, const char *others) {
    size_t length = strspn(text, "abcdefghijklmnopqrstuvwxyz");

    return length > 0 && !text[length + strspn(text + length, others)];
}

static bool is_sentence(toml_datum_t text) {
    if (text.type != TOML_STRING || text.u.str.len == 0 || text.u.s[text.u.str.len - 1] != '.') {
        return false;
    }

    for (int i = 0; i < text.u.str.len; i++) {
        if (iscntrl((unsigned char)text.u.s[i])) {
            return false;
        }
    }

    return true;
}

static double number_in(toml_datum_t value) {
    return value.type == TOML_INT64 ? (double)value.u.int64 : value.type == TOML_FP64 ? value.u.fp64 : (double)NAN;
}

static void read_number(Setting *setting, toml_datum_t limits) {
    bool pair = limits.type == TOML_ARRAY && limits.u.arr.size == 2;
    setting->kind = NUMBER;
    setting->least = pair ? number_in(limits.u.arr.elem[0]) : (double)NAN;
    setting->most = pair ? number_in(limits.u.arr.elem[1]) : (double)NAN;

    if (!isfinite(setting->least) || !isfinite(setting->most) || setting->least >= setting->most) {
        fail(setting->file, limits.lineno, "%s: “number” has to be the least and the most, such as [8, 40]",
             setting->name);
    }

    double standard = number_in(setting->standard);

    if (!(standard >= setting->least && standard <= setting->most)) {
        fail(setting->file, setting->standard.lineno, "%s: the default has to be a number within the limits",
             setting->name);
    }
}

static void read_choices(Setting *setting, toml_datum_t choices) {
    bool found = false;
    setting->kind = CHOICE;
    setting->choices = choices;

    if (choices.type != TOML_ARRAY || choices.u.arr.size < 2) {
        fail(setting->file, choices.lineno, "%s: “choices” has to be two words or more", setting->name);
    }

    for (int i = 0; i < choices.u.arr.size; i++) {
        toml_datum_t choice = choices.u.arr.elem[i];

        if (choice.type != TOML_STRING || !is_name(choice.u.s, "abcdefghijklmnopqrstuvwxyz0123456789-")) {
            fail(setting->file, choice.lineno, "%s: a choice has to be a word in small letters", setting->name);
        }

        for (int j = 0; j < i; j++) {
            if (strcmp(choices.u.arr.elem[j].u.s, choice.u.s) == 0) {
                fail(setting->file, choice.lineno, "%s: “%s” is there twice", setting->name, choice.u.s);
            }
        }

        found = found || (setting->standard.type == TOML_STRING && strcmp(choice.u.s, setting->standard.u.s) == 0);
    }

    if (!found) {
        fail(setting->file, setting->standard.lineno, "%s: the default has to be one of the choices", setting->name);
    }
}

static void read_text(Setting *setting, toml_datum_t most) {
    setting->kind = TEXT;
    setting->most = number_in(most);

    if (most.type != TOML_INT64 || !(setting->most >= 1 && setting->most <= TEXT_LIMIT)) {
        fail(setting->file, most.lineno, "%s: “text” has to be the most bytes, up to %d", setting->name, TEXT_LIMIT);
    }

    toml_datum_t standard = setting->standard;
    bool right = standard.type == TOML_STRING && standard.u.str.len > 0 && standard.u.str.len <= setting->most;

    for (int i = 0; right && i < standard.u.str.len; i++) {
        right = !iscntrl((unsigned char)standard.u.s[i]);
    }

    if (!right) {
        fail(setting->file, standard.lineno, "%s: the default has to be text on one line within the limit",
             setting->name);
    }
}

static void read_setting(Setting setting, toml_datum_t description) {
    toml_datum_t about = {0};
    toml_datum_t kind = {0};
    const char *kind_name = NULL;

    if (!is_name(setting.name, "abcdefghijklmnopqrstuvwxyz0123456789_")) {
        fail(setting.file, setting.line, "“%s” can't be the name of a setting", setting.name);
    }

    if (description.type != TOML_TABLE) {
        fail(setting.file, setting.line, "%s: a setting has to be a table", setting.name);
    }

    for (size_t i = 0; i < setting_count; i++) {
        if (strcmp(settings[i].name, setting.name) == 0) {
            fail(setting.file, setting.line, "%s is in %s:%d already", setting.name, settings[i].file,
                 settings[i].line);
        }
    }

    for (int i = 0; i < description.u.tab.size; i++) {
        const char *key = description.u.tab.key[i];
        toml_datum_t value = description.u.tab.value[i];

        if (strcmp(key, "about") == 0) {
            about = value;
        } else if (strcmp(key, "default") == 0) {
            setting.standard = value;
        } else if (strcmp(key, "number") != 0 && strcmp(key, "choices") != 0 && strcmp(key, "text") != 0) {
            fail(setting.file, value.lineno, "%s: there is nothing called “%s”", setting.name, key);
        } else if (kind_name) {
            fail(setting.file, value.lineno, "%s: it has “%s” already, so it can't have “%s”", setting.name,
                 kind_name, key);
        } else {
            kind_name = key;
            kind = value;
        }
    }

    if (about.type == TOML_UNKNOWN) {
        fail(setting.file, setting.line, "%s: “about” is missing", setting.name);
    }

    if (!is_sentence(about)) {
        fail(setting.file, about.lineno, "%s: “about” has to be on one line and end with a full stop",
             setting.name);
    }

    if (!kind_name) {
        fail(setting.file, setting.line, "%s: it needs “number”, “choices” or “text”", setting.name);
    }

    if (setting.standard.type == TOML_UNKNOWN) {
        fail(setting.file, setting.line, "%s: “default” is missing", setting.name);
    }

    setting.about = about.u.s;

    if (strcmp(kind_name, "number") == 0) {
        read_number(&setting, kind);
    } else if (strcmp(kind_name, "text") == 0) {
        read_text(&setting, kind);
    } else {
        read_choices(&setting, kind);
    }

    if (setting_count == SETTING_LIMIT) {
        fail(setting.file, setting.line, "there are too many settings");
    }

    settings[setting_count++] = setting;
}

static void read_part(const char *file) {
    const char *slash = strrchr(file, '/');
    Setting setting = {.file = file};
    int length = snprintf(setting.part, sizeof setting.part, "%s", slash ? slash + 1 : file);
    char *ending = strstr(setting.part, ".toml");

    if (length >= (int)sizeof setting.part || !ending || ending[strlen(".toml")]) {
        fail(file, 1, "the name of the file has to be a folder in src/ and .toml");
    }

    *ending = 0;

    if (!is_name(setting.part, "abcdefghijklmnopqrstuvwxyz_")) {
        fail(file, 1, "the name of the file has to be a folder in src/ and .toml");
    }

    toml_result_t result = toml_parse_file_ex(file);

    if (!result.ok) {
        int line = 1;
        int start = 0;
        sscanf(result.errmsg, "(line %d) %n", &line, &start);
        fail(file, line, "%s", result.errmsg + start);
    }

    if (result.toptab.u.tab.size == 0) {
        fail(file, 1, "it has no settings");
    }

    for (int i = 0; i < result.toptab.u.tab.size; i++) {
        setting.name = result.toptab.u.tab.key[i];
        setting.line = result.toptab.u.tab.value[i].lineno;
        read_setting(setting, result.toptab.u.tab.value[i]);
    }
}

static FILE *open_output(const char *before, const char *name) {
    char path[1024];
    int length = snprintf(path, sizeof path, "%s/%s%s", output, before, name);
    FILE *file = length < (int)sizeof path ? fopen(path, "wb") : NULL;

    if (!file) {
        perror(path);
        exit(1);
    }

    return file;
}

static void close_output(FILE *file) {
    bool failed = ferror(file);

    if (fclose(file) != 0 || failed) {
        perror(output);
        exit(1);
    }
}

// Has to be valid in both C and JSON.
static void write_text(FILE *file, const char *text) {
    fputc('"', file);

    for (; *text; text++) {
        const char *before = *text == '"' || *text == '\\' || *text == '\n' ? "\\" : "";
        fprintf(file, "%s%c", before, *text == '\n' ? 'n' : *text);
    }

    fputc('"', file);
}

static const char *number_text(double number) {
    static char text[32];

    for (int digits = 1; digits <= 17; digits++) {
        snprintf(text, sizeof text, "%.*g", digits, number);

        if (strtod(text, NULL) == number && (!strchr(text, 'e') || digits == 17)) {
            break;
        }
    }

    return text;
}

static void write_float(FILE *file, double number) {
    const char *text = number_text(number);
    fprintf(file, "%s%sf", text, strpbrk(text, ".e") ? "" : ".0");
}

static void write_constant(FILE *file, const char *name) {
    for (; *name; name++) {
        fputc(*name == '-' ? '_' : toupper((unsigned char)*name), file);
    }
}

static void write_type(FILE *file, const char *name) {
    for (bool first = true; *name; name++) {
        if (*name != '_') {
            fputc(first ? toupper((unsigned char)*name) : *name, file);
        }

        first = *name == '_';
    }
}

static void write_choice(FILE *file, const char *setting, const char *choice) {
    write_constant(file, setting);
    fputc('_', file);
    write_constant(file, choice);
}

static void write_description(FILE *file, const Setting *setting) {
    if (setting->kind == NUMBER) {
        fprintf(file, "%.*s, from %s", (int)strlen(setting->about) - 1, setting->about, number_text(setting->least));
        fprintf(file, " to %s.", number_text(setting->most));
    } else {
        fputs(setting->about, file);
    }
}

static void write_wanted(FILE *file, const Setting *setting) {
    if (setting->kind == NUMBER) {
        fprintf(file, "a number from %s", number_text(setting->least));
        fprintf(file, " to %s", number_text(setting->most));
        return;
    }

    if (setting->kind == TEXT) {
        fprintf(file, "text in quotes on one line, of up to %s bytes", number_text(setting->most));
        return;
    }

    int last = setting->choices.u.arr.size - 1;

    for (int i = 0; i <= last; i++) {
        const char *between = i == 0 ? "" : i == last ? " or " : ", ";
        fprintf(file, "%s\"%s\"", between, setting->choices.u.arr.elem[i].u.s);
    }
}

static void write_quoted(FILE *file, void (*write)(FILE *file, const Setting *setting), const Setting *setting) {
    char *text;
    size_t length;
    FILE *memory = open_memstream(&text, &length);

    if (!memory) {
        perror("make_settings");
        exit(1);
    }

    write(memory, setting);
    close_output(memory);
    write_text(file, text);
    free(text);
}

static void write_comment(FILE *file, const Setting *setting) {
    fprintf(file, "# %s: ", setting->name);
    write_description(file, setting);

    if (setting->kind == CHOICE) {
        fputs(" It can be ", file);
        write_wanted(file, setting);
        fprintf(file, ". The default is \"%s\".\n", setting->standard.u.s);
    } else if (setting->kind == TEXT) {
        fprintf(file, " The default is \"%s\".\n", setting->standard.u.s);
    } else {
        fprintf(file, " The default is %s.\n", number_text(number_in(setting->standard)));
    }
}

static bool begins_part(size_t i) {
    return i == 0 || strcmp(settings[i - 1].part, settings[i].part) != 0;
}

static bool ends_part(size_t i) {
    return i + 1 == setting_count || begins_part(i + 1);
}

static size_t part_end(size_t i) {
    while (!ends_part(i)) {
        i++;
    }

    return i + 1;
}

static void write_header(size_t start) {
    const Setting *first = &settings[start];
    size_t end = part_end(start);
    FILE *file = open_output(first->part, "_settings.h");
    fprintf(file, "// Made from %s. Change that instead.\n#pragma once\n\n", first->file);

    for (size_t i = start; i < end; i++) {
        const Setting *setting = &settings[i];

        if (setting->kind == NUMBER) {
            const char *const names[] = {"LEAST", "MOST", "DEFAULT"};
            const double values[] = {setting->least, setting->most, number_in(setting->standard)};

            for (int j = 0; j < 3; j++) {
                fputs("#define ", file);
                write_constant(file, setting->name);
                fprintf(file, "_%s ", names[j]);
                write_float(file, values[j]);
                fputc('\n', file);
            }

            continue;
        }

        if (setting->kind == TEXT) {
            fputs("#define ", file);
            write_constant(file, setting->name);
            fprintf(file, "_MOST %s\n#define ", number_text(setting->most));
            write_constant(file, setting->name);
            fputs("_DEFAULT ", file);
            write_text(file, setting->standard.u.s);
            fputc('\n', file);
            continue;
        }

        fputs("typedef enum {\n", file);

        for (int j = 0; j < setting->choices.u.arr.size; j++) {
            fputs("    ", file);
            write_choice(file, setting->name, setting->choices.u.arr.elem[j].u.s);
            fputs(",\n", file);
        }

        fputs("} ", file);
        write_type(file, setting->name);
        fputs("Setting;\n", file);
    }

    fputs("typedef struct {\n", file);

    for (size_t i = start; i < end; i++) {
        fputs("    ", file);

        if (settings[i].kind == CHOICE) {
            write_type(file, settings[i].name);
            fprintf(file, "Setting %s", settings[i].name);
        } else if (settings[i].kind == TEXT) {
            fprintf(file, "char %s[", settings[i].name);
            write_constant(file, settings[i].name);
            fputs("_MOST + 1]", file);
        } else {
            fprintf(file, "float %s", settings[i].name);
        }

        fputs("; // ", file);
        write_description(file, &settings[i]);
        fputc('\n', file);
    }

    fputs("} ", file);
    write_type(file, first->part);
    fputs("Settings;\n", file);
    close_output(file);
}

static void write_all_parts(void) {
    FILE *file = open_output("", "settings.h");
    fputs("#pragma once\n\n", file);

    for (size_t i = 0; i < setting_count; i = part_end(i)) {
        fprintf(file, "#include \"generated/%s_settings.h\"\n", settings[i].part);
    }

    fputs("\ntypedef enum {\n", file);

    for (size_t i = 0; i < setting_count; i++) {
        fputs("    SETTING_", file);
        write_constant(file, settings[i].name);
        fputs(",\n", file);
    }

    fputs("    SETTING_COUNT,\n} SettingId;\ntypedef struct {\n", file);

    for (size_t i = 0; i < setting_count; i = part_end(i)) {
        fputs("    ", file);
        write_type(file, settings[i].part);
        fprintf(file, "Settings %s;\n", settings[i].part);
    }

    fputs("} Settings;\n", file);
    close_output(file);
}

static void write_defaults(FILE *file) {
    fputs("static const Settings default_settings = {\n", file);

    for (size_t i = 0; i < setting_count; i++) {
        const Setting *setting = &settings[i];

        if (begins_part(i)) {
            fprintf(file, "    .%s = {\n", setting->part);
        }

        fprintf(file, "        .%s = ", setting->name);

        if (setting->kind == NUMBER) {
            write_float(file, number_in(setting->standard));
        } else if (setting->kind == TEXT) {
            write_text(file, setting->standard.u.s);
        } else {
            write_choice(file, setting->name, setting->standard.u.s);
        }

        fprintf(file, ",\n%s", ends_part(i) ? "    },\n" : "");
    }

    fputs("};\n", file);
}

static void write_table(void) {
    FILE *file = open_output("", "settings_table.h");
    fputs("#pragma once\n\n#include \"settings/settings.h\"\n\n#include <stddef.h>\n\n", file);
    fputs("static const Setting settings_table[SETTING_COUNT] = {\n", file);

    for (size_t i = 0; i < setting_count; i++) {
        const Setting *setting = &settings[i];
        fputs("    [SETTING_", file);
        write_constant(file, setting->name);
        fprintf(file, "] = {\n        .name = \"%s\",\n        .wanted = ", setting->name);
        write_quoted(file, write_wanted, setting);
        fprintf(file, ",\n        .place = offsetof(Settings, %s.%s),\n", setting->part, setting->name);
        fprintf(file, "        .size = sizeof(((Settings *)0)->%s.%s),\n", setting->part, setting->name);

        if (setting->kind == NUMBER) {
            fprintf(file, "        .kind = SETTING_NUMBER,\n        .least = %s,\n", number_text(setting->least));
            fprintf(file, "        .most = %s,\n", number_text(setting->most));
        } else if (setting->kind == TEXT) {
            fputs("        .kind = SETTING_TEXT,\n", file);
        } else {
            fputs("        .kind = SETTING_CHOICE,\n        .choices = (const char *const[]){", file);

            for (int j = 0; j < setting->choices.u.arr.size; j++) {
                fprintf(file, "\"%s\", ", setting->choices.u.arr.elem[j].u.s);
            }

            fputs("NULL},\n", file);
        }

        fputs("    },\n", file);
    }

    fputs("};\n", file);
    write_defaults(file);
    fputs("static const char settings_comments[] =\n", file);

    for (size_t i = 0; i < setting_count; i++) {
        fputs("    ", file);
        write_quoted(file, write_comment, &settings[i]);
        fprintf(file, "%s\n", i + 1 == setting_count ? ";" : "");
    }

    close_output(file);
}

static void write_schema(void) {
    FILE *file = open_output("", "settings.schema.json");
    fputs("{\n    \"$schema\": \"http://json-schema.org/draft-07/schema#\",\n    \"title\": \"Swan settings\",\n"
          "    \"type\": \"object\",\n    \"additionalProperties\": false,\n    \"properties\": {\n",
          file);

    for (size_t i = 0; i < setting_count; i++) {
        const Setting *setting = &settings[i];
        fprintf(file, "        \"%s\": {\n            \"description\": ", setting->name);
        write_quoted(file, write_description, setting);

        if (setting->kind == NUMBER) {
            // With only "number", Tombi doesn't explain a whole number.
            fprintf(file, ",\n            \"type\": [\"integer\", \"number\"],\n            \"minimum\": %s",
                    number_text(setting->least));
            fprintf(file, ",\n            \"maximum\": %s", number_text(setting->most));
            fprintf(file, ",\n            \"default\": %s", number_text(number_in(setting->standard)));
        } else if (setting->kind == TEXT) {
            fputs(",\n            \"type\": \"string\",\n            \"minLength\": 1", file);
            fprintf(file, ",\n            \"maxLength\": %s,\n            \"default\": ", number_text(setting->most));
            write_text(file, setting->standard.u.s);
        } else {
            fputs(",\n            \"type\": \"string\",\n            \"enum\": [", file);

            for (int j = 0; j < setting->choices.u.arr.size; j++) {
                fprintf(file, "%s\"%s\"", j == 0 ? "" : ", ", setting->choices.u.arr.elem[j].u.s);
            }

            fprintf(file, "],\n            \"default\": \"%s\"", setting->standard.u.s);
        }

        fprintf(file, "\n        }%s\n", i + 1 == setting_count ? "" : ",");
    }

    fputs("    }\n}\n", file);
    close_output(file);
}

int main(int count, char **arguments) {
    if (count < 3) {
        fprintf(stderr, "make_settings: needs a folder to write to and the files in resources/settings/\n");
        return 1;
    }

    output = arguments[1];

    for (int i = 2; i < count; i++) {
        read_part(arguments[i]);
    }

    for (size_t i = 0; i < setting_count; i = part_end(i)) {
        write_header(i);
    }

    write_all_parts();
    write_table();
    write_schema();
}
