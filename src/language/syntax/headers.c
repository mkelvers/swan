#include "headers.h"

#include "editor/text/allocate.h"
#include "frameworks.h"
#include "platform/platform.h"

#include <string.h>

enum { SCAN_LIMIT = 256 * 1024, FILE_LIMIT = 4 * 1024 * 1024, IMPORT_LIMIT = 16 };

typedef struct {
    char *paths[IMPORT_LIMIT];
    size_t count;
    char *unread[IMPORT_LIMIT]; // Headers of frameworks. If there are more, those come after these were read.
    size_t unread_count;
} Imports;

typedef struct {
    char *names[IMPORT_LIMIT];
    size_t count;
} Reading;

static void (*heard_of_framework)(void);
static bool reading;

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

static void add_import(Imports *imports, const char *path, const char *name, size_t length) {
    const char *slash = strrchr(path, '/');
    size_t folder = slash ? (size_t)(slash - path) + 1 : 0;
    char *import = allocate(folder + length + 1);
    memcpy(import, path, folder);
    memcpy(import + folder, name, length);
    import[folder + length] = 0;

    for (size_t i = 0; i < imports->count; i++) {
        if (strcmp(imports->paths[i], import) == 0) {
            free(import);
            return;
        }
    }

    imports->paths[imports->count++] = import;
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

static void add_unread(Imports *imports, const char *name, size_t length) {
    if (imports->unread_count < IMPORT_LIMIT) {
        char *copy = memcpy(allocate(length + 1), name, length);
        copy[length] = 0;
        imports->unread[imports->unread_count++] = copy;
    }
}

// Returns true if what comes after the # needs Objective-C. If that depends on another header, it is added.
static bool imports_objc(const char *path, const char *text, size_t length, Imports *imports) {
    Import import;

    if (!read_import(text, length, &import)) {
        return false;
    }

    if (import.quote == '"') {
        // In plain C it is #include, so only #import is worth reading another file for.
        if (import.import && imports->count < IMPORT_LIMIT) {
            add_import(imports, path, import.name, import.length);
        }

        return false;
    }

    const char *slash = memchr(import.name, '/', import.length);

    if (!slash || slash == import.name) {
        return false;
    }

    Framework framework = framework_known(import.name, import.length);

    if (framework == FRAMEWORK_UNREAD) {
        add_unread(imports, import.name, import.length);
    }

    return framework == FRAMEWORK_OBJC;
}

static bool has_objc(const char *path, const char *text, size_t length, Imports *imports) {
    length = length < SCAN_LIMIT ? length : SCAN_LIMIT;

    for (size_t i = 0; i < length; i++) {
        const char *rest = text + i + 1;
        size_t left = length - i - 1;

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
            if (imports_objc(path, rest, left, imports)) {
                return true;
            }

            break;
        default:
            break;
        }
    }

    return false;
}

// Only finds those that are beside the header, as nothing here knows where else to look.
static bool any_has_objc(Imports *imports) {
    for (size_t i = 0; i < imports->count; i++) {
        const char *path = imports->paths[i];
        char *text;
        size_t length;
        FileStamp stamp = platform_stamp(path);
        char error[ERROR_LIMIT];

        if (stamp.file == 0 || stamp.size > FILE_LIMIT || !platform_read(path, &text, &length, &stamp, error)) {
            continue;
        }

        bool found = has_objc(path, text, length, imports);
        free(text);

        if (found) {
            return true;
        }
    }

    return false;
}

static uint64_t hash_of(const Imports *imports) {
    uint64_t hash = 0xCBF29CE484222325u;

    for (size_t i = 0; i < imports->count; i++) {
        // The end of each path counts too.
        for (const char *byte = imports->paths[i];; byte++) {
            hash = (hash ^ (unsigned char)*byte) * 0x100000001B3u;

            if (!*byte) {
                break;
            }
        }
    }

    return hash ? hash : 1;
}

static void free_imports(Imports *imports) {
    for (size_t i = 0; i < imports->count; i++) {
        free(imports->paths[i]);
    }

    for (size_t i = 0; i < imports->unread_count; i++) {
        free(imports->unread[i]);
    }
}

static void read_frameworks(void *context) {
    const Reading *names = context;

    for (size_t i = 0; i < names->count; i++) {
        framework_read(names->names[i]);
    }
}

static void free_names(Reading *names) {
    for (size_t i = 0; i < names->count; i++) {
        free(names->names[i]);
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

// Takes the names of those that weren't read yet.
static Reading take_unread(Imports *imports) {
    Reading names = {.count = imports->unread_count};
    memcpy(names.names, imports->unread, sizeof names.names);
    imports->unread_count = 0;

    return names;
}

// The language that the header would be in with some Objective-C, or NULL if the name of the file is enough.
static Language *other_language(const char *path, const Language *language) {
    size_t length = strlen(path);
    size_t count;
    Language *all = languages_all(&count);

    if (!language || strcmp(language->name, "c") != 0 || length < 2 || strcmp(path + length - 2, ".h") != 0) {
        return NULL;
    }

    for (size_t i = 0; i < count; i++) {
        if (strcmp(all[i].name, "objc") == 0) {
            return &all[i];
        }
    }

    return NULL;
}

static FileLanguage read_header(const char *path, const char *text, size_t length, Language *c, Language *objc,
                                const FileLanguage *before, Reading *unread) {
    Imports imports = {0};
    FileLanguage found = {c, 0};
    *unread = (Reading){0};

    if (has_objc(path, text, length, &imports)) {
        found.language = objc;
    } else if (imports.count > 0) {
        found.imports = hash_of(&imports);
        found.language = before && before->imports == found.imports ? before->language : any_has_objc(&imports) ? objc : c;
    }

    if (found.language == c) {
        *unread = take_unread(&imports);
    }

    free_imports(&imports);

    return found;
}

FileLanguage language_in(const char *path, const Buffer *text, const FileLanguage *before) {
    Language *language = path ? language_for(path) : NULL;
    Language *objc = path ? other_language(path, language) : NULL;

    if (!objc) {
        return (FileLanguage){language, 0};
    }

    size_t length = buffer_length(text) < SCAN_LIMIT ? buffer_length(text) : SCAN_LIMIT;
    char *bytes = allocate(length);
    buffer_read(text, 0, length, bytes);
    Reading unread;
    FileLanguage found = read_header(path, bytes, length, language, objc, before, &unread);
    free(bytes);

    if (unread.count > 0 && !reading) {
        reading = true;
        Reading *names = allocate(sizeof *names);
        *names = unread;
        platform_background(read_frameworks, frameworks_read, names);
    } else {
        free_names(&unread);
    }

    return found;
}

Language *language_in_bytes(const char *path, const char *text, size_t length) {
    Language *language = language_for(path);
    Language *objc = other_language(path, language);
    FileLanguage found = {language, 0};
    Reading unread = {0};

    // What was read is known from then on, so there is less to read each time.
    do {
        read_frameworks(&unread);
        free_names(&unread);
        found = objc ? read_header(path, text, length, language, objc, NULL, &unread) : found;
    } while (unread.count > 0);

    return found.language;
}
