#include "test.h"

#include <ctype.h>
#include <stdbool.h>

#define TEXT_LIMIT 64
#define LIST_LIMIT 1000
#define ICON_LIMIT 16384
#define START '\x01'
#define END '\x02'

typedef struct {
    char (*texts)[TEXT_LIMIT];
    size_t count;
} List;
typedef struct {
    char name[TEXT_LIMIT];
    int font;
    unsigned character;
} Icon;
typedef struct {
    Icon icons[ICON_LIMIT];
    size_t count;
} Table;

// In the order of IconFont in src/view/frame.h.
static const char *const fonts[] = {"fi", "fa", "devicons", "mf", "octicons"};
// What File Icons has a fitting icon for, but doesn't give one to, or does with a rule that is too open to list.
static const struct {
    const char *icon;
    const char *names;
} more[] = {
    {"audio", ".caf"},
    {"babel", "babel.config.cjs babel.config.js babel.config.json babel.config.mjs"},
    {"bazel", ".bazelignore .bazelversion"},
    {"book", "readme.adoc readme.html readme.md readme.org readme.rst readme.txt"},
    {"checklist", ".just .justfile"},
    {"clojure", ".cljd"},
    {"code", ".astro .atom .axaml .cue .entitlements .fnl .gleam .gpx .move .mojo .ql .roc"},
    {"config-ts", "tsconfig.app.json tsconfig.base.json tsconfig.build.json tsconfig.node.json"},
    {"cpp", ".cppm"},
    {"database", ".duckdb .mdb .psql .soql"},
    {"docker",
     "compose.yaml compose.yml docker-compose.override.yaml docker-compose.override.yml docker-compose.yaml "
     "docker-compose.yml"},
    {"elixir", "mix"},
    {"eslint", ".eslintrc.cjs .eslintrc.js .eslintrc.json .eslintrc.yaml .eslintrc.yml"},
    {"excel", ".numbers"},
    {"font", ".otc"},
    {"gear", ".clangd .direnv .kdl .slnx .xcconfig"},
    {"git", ".fdignore .gitkeep .gitmessage .gitmodules .ignore .rgignore"},
    {"go", ".article .slide"},
    {"haxe", ".hxs"},
    {"html5", ".component .master .razor"},
    {"image", ".dng .jfif .jxl .svgx"},
    {"java", "mvnw"},
    {"js", ".es5 .es6 .es7"},
    {"json", ".har .swcrc"},
    {"key", ".cer .cert .gpg"},
    {"lock", ".lock .p12 .pfx"},
    {"markdown", ".qmd"},
    {"nimrod", ".nims"},
    {"nunjucks", ".nj"},
    {"opengl", ".slang .wgsl"},
    {"php", ".php5 .php7 .php8"},
    {"rollup", "rollup.config.js rollup.config.mjs rollup.config.ts"},
    {"solidity", ".cairo"},
    {"terminal", ".bash_aliases"},
    {"terraform", ".tofu"},
    {"tex", ".typ"},
    {"webpack",
     "webpack.common.cjs webpack.common.js webpack.common.mjs webpack.common.ts webpack.config.cjs "
     "webpack.config.js webpack.config.mjs webpack.config.ts webpack.dev.cjs webpack.dev.js webpack.dev.mjs "
     "webpack.dev.ts webpack.prod.cjs webpack.prod.js webpack.prod.mjs webpack.prod.ts"},
    {"word", ".pages"},
    {"zip", ".lz4 .pkg .zst"},
};

static void add(List *list, const char *first, const char *second) {
    // Longer names than this are rare, and only miss their icon.
    if (strlen(first) + strlen(second) >= TEXT_LIMIT || list->count == LIST_LIMIT) {
        return;
    }

    list->texts = realloc(list->texts, (list->count + 1) * sizeof *list->texts);
    CHECK(list->texts);
    snprintf(list->texts[list->count++], TEXT_LIMIT, "%s%s", first, second);
}

static List one(const char *text) {
    List list = {0};
    add(&list, text, "");

    return list;
}

// Every text of the first list with every one of the second behind it.
static void append(List *list, const List *next) {
    List joined = {0};

    for (size_t i = 0; i < list->count; i++) {
        for (size_t j = 0; j < next->count; j++) {
            add(&joined, list->texts[i], next->texts[j]);
        }
    }

    free(list->texts);
    *list = joined;
}

static void add_range(List *list, int first, int last) {
    for (int c = first; c <= last; c++) {
        add(list, (char[]){(char)c, 0}, "");
    }
}

// Something like \w, \d or a dot could be too much to list, so it gives nothing. Only what works without it stays.
static List read_escape(const char **at) {
    char c = *(*at)++;
    List list = {0};

    if (c == 'b') {
        add(&list, "", "");
    } else if (!isalnum((unsigned char)c)) {
        add_range(&list, c, c);
    }

    return list;
}

static List read_class(const char **at) {
    List list = {0};
    bool other = **at == '^';

    while (**at != ']') {
        CHECK(**at);

        if (**at == '\\') {
            (*at)++;
            List escaped = read_escape(at);

            for (size_t i = 0; i < escaped.count; i++) {
                add(&list, escaped.texts[i], "");
            }

            free(escaped.texts);
        } else if ((*at)[1] == '-' && (*at)[2] != ']') {
            add_range(&list, (*at)[0], (*at)[2]);
            *at += 3;
        } else {
            add_range(&list, **at, **at);
            (*at)++;
        }
    }

    (*at)++;
    list.count = other ? 0 : list.count;

    return list;
}

static List read_choices(const char **at);

static List read_group(const char **at) {
    bool look = false;

    if (**at == '?') {
        look = (*at)[1] != ':';
        *at += look ? strcspn(*at, "=!") + 1 : 2;
    }

    List list = read_choices(at);
    CHECK(*(*at)++ == ')');

    if (look) {
        free(list.texts);
        list = one("");
    }

    return list;
}

static List read_part(const char **at) {
    char c = *(*at)++;

    switch (c) {
    case '(':
        return read_group(at);
    case '[':
        return read_class(at);
    case '\\':
        return read_escape(at);
    case '.':
        return (List){0};
    case '^':
        return one((char[]){START, 0});
    case '$':
        return one((char[]){END, 0});
    default:
        return one((char[]){c, 0});
    }
}

static void read_repeat(const char **at, List *part) {
    if (**at == '{') {
        int times = atoi(*at + 1);
        List single = *part;
        *part = one("");

        for (int i = 0; i < times; i++) {
            append(part, &single);
        }

        free(single.texts);
        *at = strchr(*at, '}') + 1;
        *at += **at == '?';
    } else if (**at && strchr("?*+", **at)) {
        if (**at != '+') {
            add(part, "", "");
        }

        (*at)++;
    }
}

static List read_choices(const char **at) {
    List all = {0};

    do {
        List list = one("");

        while (**at && **at != '|' && **at != ')') {
            List part = read_part(at);
            read_repeat(at, &part);
            append(&list, &part);
            free(part.texts);
        }

        for (size_t i = 0; i < list.count; i++) {
            add(&all, list.texts[i], "");
        }

        free(list.texts);
    } while (**at == '|' && (*at)++);

    return all;
}

static const Icon *find(const Table *table, const char *name) {
    for (size_t i = 0; i < table->count; i++) {
        if (strcasecmp(table->icons[i].name, name) == 0) {
            return &table->icons[i];
        }
    }

    return NULL;
}

// The first one to give a name its icon wins.
static bool put(Table *table, const char *name, const Icon *icon) {
    if (find(table, name)) {
        return false;
    }

    CHECK(table->count < ICON_LIMIT && strlen(name) < TEXT_LIMIT);
    Icon *added = &table->icons[table->count++];
    *added = *icon;

    for (size_t i = 0; i <= strlen(name); i++) {
        added->name[i] = (char)tolower((unsigned char)name[i]);
    }

    return true;
}

static void put_text(Table *names, Table *endings, const char *text, const Icon *icon) {
    bool whole = text[0] == START;
    char name[TEXT_LIMIT];
    snprintf(name, sizeof name, "%s", text + whole);
    name[strcspn(name, (char[]){END, 0})] = 0;

    if (!name[0] || strchr(name, START) || strcmp(name, ".") == 0) {
        return;
    }

    put(!whole && strchr("._-", name[0]) ? endings : names, name, icon);
}

static unsigned read_character(const char *text) {
    if (text[0] == '\\') {
        return (unsigned)strtoul(text + 1, NULL, 16);
    }

    CHECK(text[0] > 0 && !text[1]);

    return (unsigned char)text[0];
}

static void read_icons(const char *path, const char *pattern, const char *font, Table *icons) {
    size_t length;
    char *text = read_file(path, &length);
    char *rest = text;
    char *line;
    size_t before = icons->count;

    while ((line = strsep(&rest, "\n"))) {
        Icon icon = {0};
        char name[TEXT_LIMIT];
        char family[TEXT_LIMIT];
        char character[TEXT_LIMIT];
        int found = font ? sscanf(line, pattern, name, character) + 1 : sscanf(line, pattern, name, family, character);

        if (found != 3) {
            continue;
        }

        while (strcmp(fonts[icon.font], font ? font : family) != 0) {
            CHECK(++icon.font < (int)(sizeof fonts / sizeof *fonts));
        }

        icon.character = read_character(character);

        // One set says code-icon where the other says octicon-code.
        char *end = strstr(name, "-icon");

        if (end && !font) {
            *end = 0;
        }

        put(icons, name, &icon);
    }

    free(text);
    CHECK(icons->count > before + 100);
}

// Has one rule on every line: ["c-icon",["dark-blue","dark-blue"],/\.c$/i,2,true], where the last means a whole path.
static void read_rules(const char *path, const Table *icons, Table *names, Table *endings, bool any_case) {
    size_t length;
    char *text = read_file(path, &length);
    char *line = strstr(text, "\n{}],\n");
    CHECK(line);
    char *rest = line + strlen("\n{}],\n");
    size_t rules = 0;

    while ((line = strsep(&rest, "\n"))) {
        char name[TEXT_LIMIT];
        char *pattern = strstr(line, "],/");

        if (sscanf(line, " %*[[]\"%63[^\"]\"", name) != 1 || !pattern) {
            continue;
        }

        pattern += 3;
        char *end = pattern;

        for (bool in_class = false; *end != '/' || in_class;) {
            CHECK(*end);
            in_class = *end == '[' || (in_class && *end != ']');
            end += *end == '\\' ? 2 : 1;
        }

        *end++ = 0;
        size_t flags = strspn(end, "gi");
        bool ignores_case = memchr(end, 'i', flags);
        end += flags;
        end += *end == ',' ? 1 + strspn(end + 1, ".0123456789") : 0;

        if (strncmp(end, ",true", 5) == 0) {
            continue;
        }

        char *own = strstr(name, "-icon");

        if (own && !own[5]) {
            *own = 0;
        }

        const Icon *icon = find(icons, strncmp(name, "icon-", 5) == 0 ? name + 5 : name);

        if (!icon) {
            fprintf(stderr, "no icon called %s\n", name);
            continue;
        }

        const char *at = pattern;
        List list = read_choices(&at);
        CHECK(!*at);
        rules++;

        if (list.count == LIST_LIMIT) {
            fprintf(stderr, "too many names: %s\n", pattern);
        }

        for (size_t i = 0; i < list.count && list.count < LIST_LIMIT; i++) {
            bool lower = true;

            for (const char *c = list.texts[i]; *c; c++) {
                lower = lower && !isupper((unsigned char)*c);
            }

            if ((ignores_case || lower) == !any_case) {
                put_text(names, endings, list.texts[i], icon);
            }
        }

        free(list.texts);
    }

    free(text);
    CHECK(rules > 1500);
}

static void add_more(const Table *icons, Table *names, Table *endings) {
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
        const Icon *icon = find(icons, more[i].icon);
        char *list = strdup(more[i].names);
        char *rest = list;
        char *name;
        CHECK(icon);

        while ((name = strsep(&rest, " "))) {
            if (!put(name[0] == '.' ? endings : names, name, icon)) {
                fprintf(stderr, "%s: File Icons has it now\n", name);
            }
        }

        free(list);
    }
}

static int compare(const void *a, const void *b) {
    return strcmp(((const Icon *)a)->name, ((const Icon *)b)->name);
}

static void print_icon(const Icon *icon) {
    unsigned c = icon->character;
    CHECK(c > ' ' && c < 0x110000);

    static const char *const labels[] = {"FILE_ICONS", "FONT_AWESOME", "DEVICONS", "MFIZZ", "OCTICONS"};
    printf("{ICON_%s, \"", labels[icon->font]);

    if (c < 0x80) {
        printf("\\x%02X", c);
    } else if (c < 0x800) {
        printf("\\x%02X\\x%02X", 0xC0 | c >> 6, 0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        printf("\\x%02X\\x%02X\\x%02X", 0xE0 | c >> 12, 0x80 | (c >> 6 & 0x3F), 0x80 | (c & 0x3F));
    } else {
        printf("\\x%02X\\x%02X\\x%02X\\x%02X", 0xF0 | c >> 18, 0x80 | (c >> 12 & 0x3F), 0x80 | (c >> 6 & 0x3F),
               0x80 | (c & 0x3F));
    }

    printf("\"}");
}

static void print_table(const char *name, Table *table) {
    qsort(table->icons, table->count, sizeof *table->icons, compare);
    printf("static const NamedIcon %s[] = {\n", name);

    for (size_t i = 0; i < table->count; i++) {
        CHECK(!strpbrk(table->icons[i].name, "\"\\"));
        printf("    {\"%s\", ", table->icons[i].name);
        print_icon(&table->icons[i]);
        printf("},\n");
    }

    printf("};\n");
}

int main(int count, char **arguments) {
    static Table icons;
    static Table names;
    static Table endings;
    CHECK(count == 4);
    read_icons(arguments[1], ".%63[^:]:before { .%63[a-z]; content: \"%63[^\"]\"", NULL, &icons);
    read_icons(arguments[2], ".octicon-%63[^:]:before { content:\"%63[^\"]\"", "octicons", &icons);
    read_rules(arguments[3], &icons, &names, &endings, false);
    // Names that only count with their capital letters come last, as Swan doesn't look at those.
    read_rules(arguments[3], &icons, &names, &endings, true);
    add_more(&icons, &names, &endings);
    printf("// Made by `just file-icons`. See ICON-LICENSES.txt.\n#pragma once\n#include \"frame.h\"\n"
           "typedef struct {\n    const char *name;\n    Icon icon;\n} NamedIcon;\nstatic const Icon default_icon = ");
    print_icon(find(&icons, "file-text"));
    printf(";\n");
    print_table("icon_names", &names);
    print_table("icon_endings", &endings);
}
