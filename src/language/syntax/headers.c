#include "headers.h"

#include "editor/text/allocate.h"
#include "frameworks.h"
#include "platform/platform.h"
#include "project_headers.h"

#include <string.h>

enum { SCAN_LIMIT = 256 * 1024, FILE_LIMIT = 4 * 1024 * 1024, READ_LIMIT = 16 };

typedef struct {
    char *names[READ_LIMIT];
    size_t count;
} Names;

typedef struct {
    const ProjectHeaders *project; // NULL if there is none, or it isn't known yet.
    Names read; // The files, so that a circle ends.
    Names unread; // Headers of frameworks. If there are more, those come after these were read.
    bool asked_project;
} Search;

static void (*heard_of_framework)(void);
static bool reading;
static const ProjectHeaders *known_project;

bool in_word(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || byte == '_' ||
           (unsigned char)byte >= 0x80;
}

size_t skip_quiet(const char *text, size_t length, size_t offset) {
    char first = text[offset];
    char second = offset + 1 < length ? text[offset + 1] : 0;
    size_t i = offset;

    if (first == '/' && second == '/') {
        for (; i < length && text[i] != '\n'; i++) {
            // A line that ends with a backslash goes on in the next one.
            i += text[i] == '\\' && i + 1 < length;
        }
    } else if (first == '/' && second == '*') {
        for (i += 2; i < length && !(text[i] == '/' && text[i - 1] == '*' && i > offset + 2);) {
            i++;
        }

        i++;
    } else if (first == '"' || first == '\'') {
        for (i++; i < length && text[i] != first && text[i] != '\n'; i++) {
            i += text[i] == '\\' && i + 1 < length;
        }

        i++;
    }

    return i < length ? i : length;
}

static bool starts_with(const char *text, size_t length, const char *word) {
    size_t size = strlen(word);

    return length >= size && memcmp(text, word, size) == 0;
}

bool begins_objc(const char *text, size_t length) {
    static const char *const words[] = {
        "autoreleasepool", "available", "class", "compatibility_alias", "encode", "implementation", "import",
        "interface", "property", "protocol", "selector", "synchronized", "throw", "try"
    };

    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        size_t size = strlen(words[i]);

        if (starts_with(text, length, words[i]) && (length == size || !in_word(text[size]))) {
            return true;
        }
    }

    return length > 0 && *text && strchr("\"[{(", *text);
}

size_t skip_spaces(const char *text, size_t length, size_t offset) {
    while (offset < length && (text[offset] == ' ' || text[offset] == '\t')) {
        offset++;
    }

    return offset;
}

void imports_add(Imports *imports, Import import) {
    if (imports->count == imports->capacity) {
        imports->capacity = 2 * imports->capacity + 16;
        imports->items = reallocate(imports->items, imports->capacity * sizeof *imports->items);
    }

    imports->items[imports->count++] = import;
}

// Takes out . and .. so that each file has one path.
static void simplify(char *path) {
    size_t kept = 0;

    for (const char *part = path; *part;) {
        size_t size = strcspn(part, "/");
        size_t whole = size + (part[size] == '/');

        if (size == 2 && memcmp(part, "..", 2) == 0 && kept > 1) {
            for (kept--; kept > 0 && path[kept - 1] != '/'; kept--) {
            }
        } else if (!(size == 1 && *part == '.') && (size > 0 || kept == 0)) {
            memmove(path + kept, part, whole);
            kept += whole;
        }

        part += whole;
    }

    path[kept] = 0;
}

char *path_beside(const char *file, const char *name, size_t length) {
    const char *slash = strrchr(file, '/');
    size_t folder = slash ? (size_t)(slash - file) + 1 : 0;
    char *path = allocate(folder + length + 1);
    memcpy(path, file, folder);
    memcpy(path + folder, name, length);
    path[folder + length] = 0;
    simplify(path);

    return path;
}

bool read_import(const char *text, size_t length, Import *import) {
    size_t at = skip_spaces(text, length, 0);
    import->import = starts_with(text + at, length - at, "import");

    if (!import->import && !starts_with(text + at, length - at, "include")) {
        return false;
    }

    at = skip_spaces(text, length, at + strlen(import->import ? "import" : "include"));

    if (at == length || (text[at] != '"' && text[at] != '<')) {
        return false;
    }

    import->quote = text[at++];
    import->name = text + at;
    import->length = 0;

    while (at + import->length < length && import->name[import->length] != '\n') {
        if (import->name[import->length] == (import->quote == '<' ? '>' : '"')) {
            return true;
        }

        import->length++;
    }

    return false;
}

static bool in_library(Import import) {
    return import.quote == '<' && memchr(import.name, '/', import.length);
}

// In plain C it is #include, so only #import is worth reading another file for. Libraries are known anyway.
static bool may_bring_objc(Import import) {
    return in_library(import) ? *import.name != '/' : import.import && import.length > 0;
}

bool has_objc(const char *text, size_t length, Imports *imports) {
    length = length < SCAN_LIMIT ? length : SCAN_LIMIT;

    for (size_t i = 0; i < length; i++) {
        const char *rest = text + i + 1;
        size_t left = length - i - 1;
        Import import;

        switch (text[i]) {
        case '/':
        case '"':
        case '\'': {
            size_t next = skip_quiet(text, length, i);
            i = next > i ? next - 1 : i;
            break;
        }
        case '@':
            if (begins_objc(rest, left)) {
                return true;
            }

            break;
        case '#':
            if (read_import(rest, left, &import) && may_bring_objc(import)) {
                imports_add(imports, import);
            }

            break;
        default:
            break;
        }
    }

    return false;
}

static bool keep(Names *names, char *name) {
    bool fits = names->count < READ_LIMIT;

    if (fits) {
        names->names[names->count++] = name;
    } else {
        free(name);
    }

    return fits;
}

static bool named_has_objc(Search *search, Import import) {
    HeaderAnswer answer = search->project ? project_header_named(search->project, import) : HEADER_UNKNOWN;

    if (answer == HEADER_UNKNOWN && in_library(import)) {
        Framework framework = framework_known(import.name, import.length);

        if (framework == FRAMEWORK_OBJC) {
            search->asked_project = false;
            return true;
        }

        if (framework == FRAMEWORK_UNREAD) {
            char *name = memcpy(allocate(import.length + 1), import.name, import.length);
            name[import.length] = 0;
            keep(&search->unread, name);
        }
    }

    search->asked_project = true;

    return answer == HEADER_OBJC;
}

static bool text_needs_objc(Search *search, const char *path, const char *text, size_t length);

// Takes the path.
static bool file_needs_objc(Search *search, char *path, FileStamp stamp) {
    HeaderAnswer answer = search->project ? project_header_at(search->project, path, stamp) : HEADER_UNKNOWN;

    if (answer != HEADER_UNKNOWN) {
        search->asked_project = true;
        free(path);
        return answer == HEADER_OBJC;
    }

    for (size_t i = 0; i < search->read.count; i++) {
        if (strcmp(search->read.names[i], path) == 0) {
            free(path);
            return false;
        }
    }

    if (stamp.size > FILE_LIMIT) {
        free(path);
        return false;
    }

    // With more than that, the project knows once it was read in the background.
    if (!keep(&search->read, path)) {
        search->asked_project = true;
        return false;
    }

    char *text;
    size_t length;
    char error[ERROR_LIMIT];

    if (!platform_read(path, &text, &length, &stamp, error)) {
        return false;
    }

    bool needs = text_needs_objc(search, path, text, length);
    free(text);

    return needs;
}

static bool any_named_has_objc(Search *search, const Imports *imports) {
    bool found = false;

    for (size_t i = 0; i < imports->count && !found; i++) {
        found = imports->items[i].quote == '<' && named_has_objc(search, imports->items[i]);
    }

    return found;
}

static bool any_beside_has_objc(Search *search, const char *path, const Imports *imports) {
    bool found = false;

    for (size_t i = 0; i < imports->count && !found; i++) {
        Import import = imports->items[i];

        if (import.quote != '"') {
            continue;
        }

        char *beside = path_beside(path, import.name, import.length);
        FileStamp stamp = platform_stamp(beside);

        if (stamp.file != 0) {
            found = file_needs_objc(search, beside, stamp);
        } else {
            free(beside);
            found = named_has_objc(search, import);
        }
    }

    return found;
}

static bool text_needs_objc(Search *search, const char *path, const char *text, size_t length) {
    Imports imports = {0};
    bool needs = has_objc(text, length, &imports) || any_named_has_objc(search, &imports) ||
                 any_beside_has_objc(search, path, &imports);
    free(imports.items);

    return needs;
}

static uint64_t hash_of(const Imports *imports) {
    uint64_t hash = 0;

    for (size_t i = 0; i < imports->count; i++) {
        Import import = imports->items[i];

        if (import.quote == '"') {
            hash = hash ? hash : 0xCBF29CE484222325u;

            // The end of each name counts too.
            for (size_t j = 0; j <= import.length; j++) {
                hash = (hash ^ (unsigned char)import.name[j]) * 0x100000001B3u;
            }

            hash = hash ? hash : 1;
        }
    }

    return hash;
}

static void free_names(Names *names) {
    for (size_t i = 0; i < names->count; i++) {
        free(names->names[i]);
    }
}

static void read_frameworks(void *context) {
    const Names *names = context;

    for (size_t i = 0; i < names->count; i++) {
        framework_read(names->names[i]);
    }
}

static void frameworks_read(void *context) {
    free_names(context);
    free(context);
    reading = false;

    if (heard_of_framework) {
        heard_of_framework();
    }
}

void headers_report_to(void (*heard)(void)) {
    heard_of_framework = heard;
}

void headers_look_in(const ProjectHeaders *project) {
    known_project = project;
}

Language *language_with_objc(const char *path) {
    size_t length = strlen(path);

    if (length < 2 || strcmp(path + length - 2, ".h") != 0) {
        return NULL;
    }

    const Language *language = language_for(path);
    size_t count;
    Language *all = languages_all(&count);

    if (!language || strcmp(language->name, "c") != 0) {
        return NULL;
    }

    for (size_t i = 0; i < count; i++) {
        if (strcmp(all[i].name, "objc") == 0) {
            return &all[i];
        }
    }

    return NULL;
}

FileLanguage language_in(const char *path, const Buffer *text, const FileLanguage *before) {
    Language *objc = path ? language_with_objc(path) : NULL;
    FileLanguage found = {.language = path ? language_for(path) : NULL};

    if (!objc) {
        return found;
    }

    size_t length = buffer_length(text) < SCAN_LIMIT ? buffer_length(text) : SCAN_LIMIT;
    char *bytes = allocate(length);
    buffer_read(text, 0, length, bytes);
    Search search = {.project = known_project && project_headers_cover(known_project, path) ? known_project : NULL};
    Imports imports = {0};

    if (has_objc(bytes, length, &imports)) {
        found.language = objc;
    } else if (any_named_has_objc(&search, &imports)) {
        found.language = objc;
        found.project = search.asked_project;
    } else {
        found.imports = hash_of(&imports);

        if (before && found.imports && before->imports == found.imports) {
            found.language = before->language;
            search.asked_project |= before->project;
        } else if (any_beside_has_objc(&search, path, &imports)) {
            found.language = objc;
        }

        found.project = search.asked_project;
    }

    free(imports.items);
    free(bytes);
    free_names(&search.read);

    if (found.language != objc && search.unread.count > 0 && !reading) {
        reading = true;
        Names *names = allocate(sizeof *names);
        *names = search.unread;
        platform_background(read_frameworks, frameworks_read, names);
    } else {
        free_names(&search.unread);
    }

    return found;
}
