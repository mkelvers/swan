#include "test.h"

#include <ctype.h>
#include <stdbool.h>

#define LIMIT 1024
#define NAME_LIMIT 64

typedef struct {
    char name[NAME_LIMIT];
    unsigned glyph;
} Entry;
typedef struct {
    Entry entries[LIMIT];
    size_t count;
} List;

// What Seti has an icon for, but doesn't give one to.
static const struct {
    const char *icon;
    const char *names;
} more[] = {
    {"R", ".rds .rdata .rproj .rprofile"},
    {"asm", ".nasm"},
    {"audio", ".aac .aif .aiff .caf .m4a .mid .midi .opus .wma"},
    {"c-sharp", ".csx"},
    {"clojure", ".bb .cljd"},
    {"config", ".clang-format .clang-tidy .clangd .cnf .ini .pbxproj .sln .slnx .xcconfig"},
    {"cpp", ".cppm .inl .ino .ipp .ixx .tpp"},
    {"css", ".pcss .postcss"},
    {"csv", ".tsv"},
    {"db", ".db .db3 .duckdb .mdb .mysql .pgsql .psql .sqlite .sqlite3"},
    {"docker", "compose.yaml compose.yml containerfile"},
    {"elixir", ".eex .heex .leex"},
    {"eslint", "eslint.config.cjs eslint.config.mjs eslint.config.mts eslint.config.ts"},
    {"f-sharp", ".fsi"},
    {"font", ".otc .ttc"},
    {"git", ".diff .git-blame-ignore-revs .gitmessage .mailmap .patch"},
    {"git_ignore", ".fdignore .ignore .prettierignore .rgignore"},
    {"github", "codeowners"},
    {"go2", "go.mod go.sum go.work"},
    {"gradle", "gradlew"},
    {"html", ".astro .htm .razor .xhtml"},
    {"illustrator", ".eps"},
    {"image", ".bmp .dng .exr .hdr .heic .heif .icns .jfif .jxl .pbm .pgm .ppm .raw .tga .tif"},
    {"json", ".code-workspace .geojson .har .json5 .jsonc .jsonl .jsonnet .ndjson .prettierrc .swcrc .webmanifest"},
    {"license", "copyright notice unlicense"},
    {"lock", ".asc .gpg .lock .p12 .pfx .pub"},
    {"makefile", ".cmake .just .justfile .mak .mk .ninja justfile"},
    {"markdown", ".mdown .mdx .mkd .qmd"},
    {"maven", "mvnw.cmd"},
    {"npm", ".nvmrc package-lock.json package.json"},
    {"perl", ".pm .pod"},
    {"php", ".phtml"},
    {"prolog", ".prolog"},
    {"python", ".pxd .pyi .pyw .pyx pipfile"},
    {"ruby", ".gemspec .podspec .rake .rbi .ru brewfile fastfile gemfile.lock podfile podfile.lock rakefile vagrantfile"},
    {"scala", ".sc"},
    {"shell", ".bash .bash_aliases .bash_logout .bash_profile .command .csh .ksh .nu .profile .zprofile .zshenv"},
    {"terraform", ".hcl .tfstate .tofu"},
    {"tex", ".bib .ltx"},
    {"typescript", ".cts .mts"},
    {"video", ".flv .m4v .mkv .mpeg .wmv"},
    {"wat", ".wast"},
    {"windows", ".dll .exe .msi"},
    {"word", ".docm .dot .dotx .odt .pages .rtf"},
    {"xls", ".numbers .ods .xlsb .xlsm .xltx"},
    {"xml",
     ".atom .axaml .csproj .entitlements .fsproj .gpx .kml .plist .props .resx .rss .storyboard .targets .vbproj "
     ".vcxproj .wsdl .xaml .xib .xsd .xsl .xslt"},
    {"zip", ".7z .apk .br .bz2 .deb .dmg .ear .gz .iso .lz4 .pkg .rar .rpm .tar .tgz .war .xz .zst"},
};

static void put(List *list, const char *name, unsigned glyph) {
    char lower[NAME_LIMIT] = {0};
    CHECK(strlen(name) < NAME_LIMIT);

    for (size_t i = 0; name[i]; i++) {
        lower[i] = (char)tolower((unsigned char)name[i]);
    }

    size_t i = 0;

    while (i < list->count && strcmp(list->entries[i].name, lower) != 0) {
        i++;
    }

    CHECK(i < LIMIT);
    list->count += i == list->count;
    memcpy(list->entries[i].name, lower, NAME_LIMIT);
    list->entries[i].glyph = glyph;
}

static unsigned find(const List *list, const char *name) {
    for (size_t i = 0; i < list->count; i++) {
        if (strcasecmp(list->entries[i].name, name) == 0) {
            return list->entries[i].glyph;
        }
    }

    return 0;
}

static void read_glyphs(const char *path, List *glyphs) {
    size_t length;
    char *text = read_file(path, &length);
    char *rest = text;
    char *line;

    while ((line = strsep(&rest, "\n"))) {
        char name[NAME_LIMIT];
        unsigned glyph;

        if (sscanf(line, " @%63[^:]: '\\%x'", name, &glyph) == 2) {
            put(glyphs, name, glyph);
        }
    }

    free(text);
    CHECK(glyphs->count > 100 && find(glyphs, "default"));
}

static void read_names(const char *path, const List *glyphs, List *names) {
    size_t length;
    char *text = read_file(path, &length);
    char *rest = text;
    char *line;

    while ((line = strsep(&rest, "\n"))) {
        char name[NAME_LIMIT];
        char icon[NAME_LIMIT];

        if (sscanf(line, " .icon-set(\"%63[^\"]\", \"%63[^\"]\"", name, icon) != 2 &&
            sscanf(line, " .icon-partial(\"%63[^\"]\", \"%63[^\"]\"", name, icon) != 2) {
            continue;
        }

        unsigned glyph = find(glyphs, icon);

        // It lists an icon for Vite, but the font doesn't have it.
        if (glyph) {
            put(names, name, glyph);
        } else {
            fprintf(stderr, "%s: no icon called %s\n", name, icon);
        }
    }

    free(text);
    CHECK(names->count > 300);
}

static void add_more(const List *glyphs, List *names) {
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
        unsigned glyph = find(glyphs, more[i].icon);
        char *list = strdup(more[i].names);
        char *rest = list;
        char *name;
        CHECK(glyph);

        while ((name = strsep(&rest, " "))) {
            if (find(names, name)) {
                fprintf(stderr, "%s: Seti has it now\n", name);
            }

            put(names, name, glyph);
        }

        free(list);
    }
}

static int compare(const void *a, const void *b) {
    return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name);
}

static void print_glyph(unsigned glyph) {
    CHECK(glyph >= 0x800 && glyph < 0x10000);
    printf("\"\\x%02X\\x%02X\\x%02X\"", 0xE0 | glyph >> 12, 0x80 | (glyph >> 6 & 0x3F), 0x80 | (glyph & 0x3F));
}

int main(int count, char **arguments) {
    static List glyphs;
    static List names;
    CHECK(count == 3);
    read_glyphs(arguments[1], &glyphs);
    read_names(arguments[2], &glyphs, &names);
    add_more(&glyphs, &names);
    qsort(names.entries, names.count, sizeof *names.entries, compare);
    printf("// Copyright (c) 2014 Jesse Weed. See SETI-LICENSE.txt.\n#pragma once\n#define DEFAULT_ICON ");
    print_glyph(find(&glyphs, "default"));
    printf("\nstatic const struct {\n    const char *name, *icon;\n} file_icons[] = {\n");

    for (size_t i = 0; i < names.count; i++) {
        printf("    {\"%s\", ", names.entries[i].name);
        print_glyph(names.entries[i].glyph);
        printf("},\n");
    }

    printf("};\n");
}
