#include "test.h"

#include <ctype.h>
#include <stdbool.h>

enum {
    PICTOGRAPH = 16,
    CONSONANT = 32,
    LINKER = 64,
    CONJUNCT_EXTEND = 128,
    WIDE = 256,
};

typedef struct {
    const char *name;
    uint32_t value;
} Property;

typedef struct {
    uint32_t first;
    uint32_t last;
    char *fields[4];
} Record;

static const char *const breaks[] = {"Other",   "CR",          "LF", "Control", "Extend", "ZWJ", "Regional_Indicator",
                                     "Prepend", "SpacingMark", "L",  "V",       "T",      "LV",  "LVT"};
#define BREAK_COUNT (sizeof breaks / sizeof *breaks)
#define POINT_COUNT 0x110000

static uint32_t properties[POINT_COUNT];

static char *trim(char *text) {
    while (isspace((unsigned char)*text)) {
        text++;
    }

    size_t length = strlen(text);

    while (length > 0 && isspace((unsigned char)text[length - 1])) {
        text[--length] = 0;
    }

    return text;
}

static bool next_record(char **text, Record *record) {
    char *line;

    while ((line = strsep(text, "\n"))) {
        line[strcspn(line, "#")] = 0;
        char *points = trim(strsep(&line, ";"));

        if (!line) {
            continue;
        }

        *record = (Record){0};
        int read = sscanf(points, "%x..%x", &record->first, &record->last);
        CHECK(read > 0);
        record->last = read == 1 ? record->first : record->last;
        CHECK(record->first <= record->last && record->last < POINT_COUNT);

        for (int i = 0; i < 4 && line; i++) {
            record->fields[i] = trim(strsep(&line, ";"));
        }

        return true;
    }

    return false;
}

static char *read_table(const char *folder, const char *name) {
    char path[1024];
    size_t length;
    CHECK(snprintf(path, sizeof path, "%s/%s", folder, name) < (int)sizeof path);

    return read_file(path, &length);
}

static void add_properties(const char *folder, const char *name, const char *group, const Property *known, size_t count) {
    char *table = read_table(folder, name);
    char *rest = table;
    Record record;
    size_t used = 0;

    while (next_record(&rest, &record)) {
        if (group && strcmp(record.fields[0], group) != 0) {
            continue;
        }

        const char *value = record.fields[group ? 1 : 0];

        for (size_t i = 0; i < count; i++) {
            if (!value || strcmp(value, known[i].name) != 0) {
                continue;
            }

            used++;

            for (uint32_t point = record.first; point <= record.last; point++) {
                properties[point] |= known[i].value;
            }
        }
    }

    CHECK(used > 0);
    free(table);
}

static void add_breaks(const char *folder) {
    char *table = read_table(folder, "GraphemeBreakProperty.txt");
    char *rest = table;
    Record record;

    while (next_record(&rest, &record)) {
        uint32_t value = 0;

        while (value < BREAK_COUNT && strcmp(record.fields[0], breaks[value]) != 0) {
            value++;
        }

        CHECK(value < BREAK_COUNT);

        for (uint32_t point = record.first; point <= record.last; point++) {
            properties[point] |= value;
        }
    }

    free(table);
}

static void print_names(void) {
    printf("// Copyright 1991-2025 Unicode, Inc. https://www.unicode.org/terms_of_use.html\n"
           "#pragma once\n#include <stdint.h>\nenum {\n");

    for (size_t i = 0; i < BREAK_COUNT; i++) {
        printf("    BREAK_");

        for (const char *letter = breaks[i]; *letter; letter++) {
            putchar(toupper((unsigned char)*letter));
        }

        printf(" = %zu,\n", i);
    }

    printf("    BREAK_MASK = 15,\n    PICTOGRAPH = %d,\n    CONSONANT = %d,\n    LINKER = %d,\n"
           "    CONJUNCT_EXTEND = %d,\n    WIDE = %d,\n};\n",
           PICTOGRAPH, CONSONANT, LINKER, CONJUNCT_EXTEND, WIDE);
}

static void print_ranges(void) {
    printf("static const struct {\n    uint32_t first, last, properties;\n} property_ranges[] = {\n");

    for (uint32_t first = 0, last; first < POINT_COUNT; first = last + 1) {
        last = first;

        while (last + 1 < POINT_COUNT && properties[last + 1] == properties[first]) {
            last++;
        }

        if (properties[first]) {
            printf("    {0x%X, 0x%X, %u},\n", first, last, properties[first]);
        }
    }

    printf("};\n");
}

static void print_folds(const char *folder) {
    char *table = read_table(folder, "CaseFolding.txt");
    char *rest = table;
    Record record;
    printf("static const struct {\n    uint32_t from, to;\n} case_folds[] = {\n");

    while (next_record(&rest, &record)) {
        if (strcmp(record.fields[0], "C") == 0 || strcmp(record.fields[0], "S") == 0) {
            printf("    {0x%X, 0x%lX},\n", record.first, strtoul(record.fields[1], NULL, 16));
        }
    }

    printf("};\n");
    free(table);
}

int main(int count, char **arguments) {
    CHECK(count == 2);
    const char *folder = arguments[1];
    const Property emoji[] = {{"Extended_Pictographic", PICTOGRAPH}, {"Emoji_Presentation", WIDE}};
    const Property conjuncts[] = {{"Consonant", CONSONANT}, {"Linker", LINKER}, {"Extend", CONJUNCT_EXTEND}};
    const Property widths[] = {{"W", WIDE}, {"F", WIDE}};
    add_breaks(folder);
    add_properties(folder, "emoji-data.txt", NULL, emoji, 2);
    add_properties(folder, "DerivedCoreProperties.txt", "InCB", conjuncts, 3);
    add_properties(folder, "EastAsianWidth.txt", NULL, widths, 2);
    print_names();
    print_ranges();
    print_folds(folder);
}
