#include "test.h"

#include <ctype.h>
#include <stdbool.h>

#define LIMIT 2048
#define NAME_LIMIT 64

typedef struct {
    char name[NAME_LIMIT];
    char icon[NAME_LIMIT];
} Entry;
typedef struct {
    Entry entries[LIMIT];
    size_t count;
} Table;

// What Zed gives no icon of its own, with the one of its icons that fits best.
static const struct {
    const char *icon;
    const char *names;
} more[] = {
    {"archive", ".7z .apk .br .bz2 .deb .dmg .ear .gz .iso .jar .lz4 .pkg .rar .rpm .tar .tgz .war .whl .xz .zip .zst"},
    {"audio", ".aif .aiff .caf .mid .midi"},
    {"book",
     ".adoc .bib .epub .key .latex .numbers .org .pages .qmd .rst .tex .typ authors changelog contributing contributors "
     "copying licence license notice readme unlicense"},
    {"c", ".m"},
    {"code",
     ".ada .adb .ads .agda .ahk .apl .applescript .as .asm .au3 .awk .bf .bicep .cbl .clj .cljc .cljs .cob .comp .coq .cr "
     ".cs .csx .cue .cypher .d .dhall .do .e .ecr .edn .el .f .f03 .f90 .f95 .factor .fnl .for .forth .frag .fth .gd "
     ".geojson .glsl .gradle .groovy .har .hlsl .hx .idr .json5 .jsonl .jsonnet .lean .lisp .lsp .map .mat .mojo .move "
     ".nb .ndjson .pas .pl .pm .pony .pro .prolog .proto .purs .ql .raku .re .red .rego .res .resi .s .sas .shader .sol "
     ".st .sv .svh .thrift .vb .vert .vhd .vhdl .vim .wasm .wat .webmanifest"},
    {"cpp", ".cu .cuh .ino .ipp .mm .tpp"},
    {"css", ".less .styl"},
    {"database", ".db3 .duckdb .parquet .sqlite3"},
    {"diff", ".patch"},
    {"eslint", ".eslintrc.cjs .eslintrc.yaml .eslintrc.yml"},
    {"font", ".eot .otc .ttc"},
    {"fsharp", ".fsi .fsx"},
    {"git", ".git-blame-ignore-revs .gitconfig .gitmessage .mailmap codeowners"},
    {"go", "go.sum"},
    {"haskell", ".cabal .lhs"},
    {"html",
     ".csproj .ejs .entitlements .erb .fsproj .haml .j2 .jinja .liquid .mustache .njk .pug .slim .storyboard .twig "
     ".vbproj .xaml .xhtml .xib .xsd .xsl .xslt"},
    {"image", ".ai .dng .eps .exr .fig .icns .raw .sketch .tga .tif"},
    {"info", ".err .out"},
    {"java", ".class"},
    {"javascript", ".es6 .jsm"},
    {"kotlin", ".kts"},
    {"lock", ".asc .cer .crt .gpg .p12 .pem .pfx .pub"},
    {"lua", ".rockspec"},
    {"package", ".a .bin .blend .dylib .exe .fbx .glb .gltf .lib .msi .o .obj .so .stl"},
    {"php", ".phtml"},
    {"python", ".pyi .pyw .pyx pipfile"},
    {"r", ".rmd"},
    {"ruby", ".gemspec .podspec .rake .ru brewfile fastfile gemfile rakefile vagrantfile"},
    {"settings",
     ".bazel .bzl .cfg .clang-format .clang-tidy .clangd .cmake .cnf .config .env .npmrc .nvmrc .properties .sln "
     ".xcconfig cmakelists.txt"},
    {"terminal", ".bat .cmd .command .csh .just .ksh .mk .ninja gnumakefile justfile makefile"},
    {"terraform", ".tfstate .tofu"},
    {"video", ".flv .mpeg .mpg .ogv"},
};

static const char *find(const Table *table, const char *name) {
    for (size_t i = 0; i < table->count; i++) {
        if (strcasecmp(table->entries[i].name, name) == 0) {
            return table->entries[i].icon;
        }
    }

    return NULL;
}

// The first one to give a name its icon wins.
static bool put(Table *table, const char *name, const char *icon) {
    if (find(table, name)) {
        return false;
    }

    CHECK(table->count < LIMIT && strlen(name) < NAME_LIMIT && strlen(icon) < NAME_LIMIT);
    Entry *entry = &table->entries[table->count++];
    strcpy(entry->icon, icon);

    for (size_t i = 0; i <= strlen(name); i++) {
        entry->name[i] = (char)tolower((unsigned char)name[i]);
    }

    return true;
}

// Reads one constant of Zed, which has lines such as ("c", &["c", "h"]), and gives each name behind the first its key.
static void read_constant(const char *source, const char *constant, Table *table) {
    const char *at = strstr(source, constant);
    CHECK(at);
    at = strstr(at, "= &[");
    CHECK(at);
    const char *end = strstr(at, "\n];");
    CHECK(end);
    char key[NAME_LIMIT] = "";

    for (; at < end; at++) {
        if (*at == '(') {
            key[0] = 0;
        }

        if (*at != '"') {
            continue;
        }

        size_t length = strcspn(++at, "\"");
        CHECK(length < NAME_LIMIT);
        char text[NAME_LIMIT];
        snprintf(text, sizeof text, "%.*s", (int)length, at);
        at += length;

        if (key[0]) {
            put(table, text, key);
        } else {
            strcpy(key, text);
        }
    }

    CHECK(table->count > 0);
}

// Zed has the icon of each kind the other way round: ("rust", "icons/file_icons/rust.svg").
static const char *icon_of(const Table *paths, const char *kind, char icon[NAME_LIMIT]) {
    for (size_t i = 0; i < paths->count; i++) {
        if (strcmp(paths->entries[i].icon, kind) == 0) {
            CHECK(sscanf(paths->entries[i].name, "icons/file_icons/%63[^.].svg", icon) == 1);

            return strcmp(icon, "file") == 0 ? NULL : icon;
        }
    }

    return NULL;
}

static void read_paths(const char *source, Table *paths) {
    const char *at = strstr(source, "const FILE_ICONS");
    CHECK(at);
    const char *end = strstr(at, "\n];");
    CHECK(end);

    while ((at = strstr(at, "(\"")) && at < end) {
        CHECK(paths->count < LIMIT);
        Entry *entry = &paths->entries[paths->count++];
        CHECK(sscanf(at, "(\"%63[^\"]\", \"%63[^\"]\"", entry->icon, entry->name) == 2);
        at++;
    }

    CHECK(paths->count > 50);
}

static void add_zed(const char *source, Table *names, Table *endings) {
    static Table paths;
    static Table stems;
    static Table suffixes;
    char icon[NAME_LIMIT];
    read_paths(source, &paths);
    read_constant(source, "const FILE_STEMS_BY_ICON_KEY", &stems);
    read_constant(source, "const FILE_SUFFIXES_BY_ICON_KEY", &suffixes);

    for (size_t i = 0; i < stems.count; i++) {
        if (icon_of(&paths, stems.entries[i].icon, icon)) {
            put(names, stems.entries[i].name, icon);
        }
    }

    for (size_t i = 0; i < suffixes.count; i++) {
        const char *suffix = suffixes.entries[i].name;
        char ending[NAME_LIMIT];
        CHECK(snprintf(ending, sizeof ending, ".%s", suffix) < NAME_LIMIT);

        if (!icon_of(&paths, suffixes.entries[i].icon, icon)) {
            continue;
        }

        put(endings, ending, icon);

        // This is also how it lists whole names.
        if (strpbrk(suffix, "._")) {
            put(names, suffix, icon);
        }
    }
}

static void add_more(Table *names, Table *endings) {
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
        char *list = strdup(more[i].names);
        char *rest = list;
        char *name;

        while ((name = strsep(&rest, " "))) {
            if (!put(name[0] == '.' ? endings : names, name, more[i].icon)) {
                fprintf(stderr, "%s: Zed has it now\n", name);
            }
        }

        free(list);
    }
}

static int compare(const void *a, const void *b) {
    return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name);
}

static void print_table(const char *name, Table *table) {
    qsort(table->entries, table->count, sizeof *table->entries, compare);
    printf("static const NamedIcon %s[] = {\n", name);

    for (size_t i = 0; i < table->count; i++) {
        printf("    {\"%s\", \"%s\"},\n", table->entries[i].name, table->entries[i].icon);
    }

    printf("};\n");
}

static void print_shape(const char *folder, const char *icon) {
    char path[1024];
    size_t length;
    CHECK(snprintf(path, sizeof path, "%s/%s.svg", folder, icon) < (int)sizeof path);
    char *svg = read_file(path, &length);
    printf("    {\"%s\",\n     \"", icon);

    for (size_t i = 0; i < length; i++) {
        if (svg[i] == '\n') {
            printf("%s", i + 1 < length ? "\"\n     \"" : "");
        } else {
            printf("%s%c", svg[i] == '"' || svg[i] == '\\' ? "\\" : "", svg[i]);
        }
    }

    printf("\"},\n");
    free(svg);
}

static void print_shapes(const char *folder, const Table *names, const Table *endings) {
    static Table icons;
    put(&icons, "chevron_down", "");
    put(&icons, "chevron_right", "");
    put(&icons, "file", "");

    for (size_t i = 0; i < names->count; i++) {
        put(&icons, names->entries[i].icon, "");
    }

    for (size_t i = 0; i < endings->count; i++) {
        put(&icons, endings->entries[i].icon, "");
    }

    qsort(icons.entries, icons.count, sizeof *icons.entries, compare);
    printf("static const struct {\n    const char *name, *svg;\n} icon_shapes[] = {\n");

    for (size_t i = 0; i < icons.count; i++) {
        print_shape(folder, icons.entries[i].name);
    }

    printf("};\n");
}

int main(int count, char **arguments) {
    static Table names;
    static Table endings;
    size_t length;
    CHECK(count == 4);
    char *source = read_file(arguments[1], &length);
    add_zed(source, &names, &endings);
    add_more(&names, &endings);
    free(source);
    printf("// Made by `just file-icons` from Zed. See ICON-LICENSES.txt.\n#pragma once\n");

    if (strcmp(arguments[3], "names") == 0) {
        printf("typedef struct {\n    const char *name, *icon;\n} NamedIcon;\n");
        print_table("icon_names", &names);
        print_table("icon_endings", &endings);
    } else {
        print_shapes(arguments[2], &names, &endings);
    }
}
