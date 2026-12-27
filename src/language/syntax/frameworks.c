#include "frameworks.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <stdatomic.h>
#include <string.h>

enum { HEADER_LIMIT = 2000, DEPTH_LIMIT = 64 };

typedef struct Known {
    struct Known *next;
    Framework framework;
    size_t length;
    char name[]; // Ends with a slash if it stands for everything that begins with it.
} Known;
typedef Known *KnownList;

typedef struct {
    char *name; // As it was imported, so that it is only looked for once.
    uint64_t hash;
    char *path;
} Header;

typedef struct {
    Header *items; // Those that were read, and then those that still have to be.
    size_t count;
    size_t capacity;
} Headers;

typedef enum {
    BRANCH_SKIPPED, // C doesn't get there.
    BRANCH_POSSIBLE,
    BRANCH_TAKEN,
    BRANCH_PAST, // An earlier one was taken.
} Branch;

// Only grows, so that any thread can read it without a lock.
static _Atomic KnownList all_known;

Framework framework_known(const char *name, size_t length) {
    for (const Known *known = all_known; known; known = known->next) {
        bool same = known->length == length || (known->length < length && known->name[known->length - 1] == '/');

        if (same && memcmp(known->name, name, known->length) == 0) {
            return known->framework;
        }
    }

    return FRAMEWORK_UNREAD;
}

static void remember(const char *name, size_t length, Framework framework) {
    Known *known = allocate(sizeof *known + length);
    known->framework = framework;
    known->length = length;
    memcpy(known->name, name, length);
    known->next = all_known;

    while (!atomic_compare_exchange_weak(&all_known, &known->next, known)) {
    }
}

static bool exists(const char *path) {
    return platform_stamp(path).file != 0;
}

// The path of Name/Header.h in a folder with frameworks, or of the framework itself without a header.
static char *path_in(const char *folder, size_t length, const char *name, bool header) {
    static const char middle[] = ".framework/Headers";
    size_t framework = strcspn(name, "/");
    const char *rest = header ? name + framework : "";
    size_t size = length + framework + sizeof middle + strlen(rest) + 1;
    char *path = allocate(size);
    snprintf(path, size, "%.*s/%.*s%s%s", (int)length, folder, (int)framework, name, middle, rest);

    if (header ? !exists(path) : !platform_is_folder(path)) {
        free(path);
        return NULL;
    }

    return path;
}

// A framework can have others inside, and those find each other too.
static char *path_from(const char *header, const char *name) {
    static const char mark[] = ".framework/";
    static const char inside[] = "/Frameworks";
    size_t length = strlen(header);
    size_t outermost = 0;

    for (size_t i = length; i-- > 0;) {
        if (strncmp(header + i, mark, sizeof mark - 1) != 0) {
            continue;
        }

        outermost = i;
        size_t end = i + sizeof mark - 2;
        char *folder = allocate(end + sizeof inside);
        memcpy(folder, header, end);
        memcpy(folder + end, inside, sizeof inside);
        char *path = path_in(folder, end + sizeof inside - 1, name, true);
        free(folder);

        if (path) {
            return path;
        }
    }

    while (outermost > 0 && header[outermost] != '/') {
        outermost--;
    }

    return path_in(header, outermost, name, true);
}

static uint64_t hash_of(const char *text) {
    uint64_t hash = 0xCBF29CE484222325u;

    for (; *text; text++) {
        hash = (hash ^ (unsigned char)*text) * 0x100000001B3u;
    }

    return hash;
}

// Takes the name.
static bool is_new(const Headers *headers, char *name, uint64_t hash) {
    for (size_t i = 0; i < headers->count; i++) {
        if (headers->items[i].hash == hash && strcmp(headers->items[i].name, name) == 0) {
            free(name);
            return false;
        }
    }

    return true;
}

// Takes the name and the path, which can be NULL.
static void add(Headers *headers, char *name, uint64_t hash, char *path) {
    if (headers->count == headers->capacity) {
        headers->capacity = 2 * headers->capacity + 64;
        headers->items = reallocate(headers->items, headers->capacity * sizeof *headers->items);
    }

    headers->items[headers->count++] = (Header){name, hash, path};
}

static void add_import(Headers *headers, const char *from, Import import) {
    bool beside = import.quote == '"';

    if (headers->count >= HEADER_LIMIT || (!beside && !memchr(import.name, '/', import.length))) {
        return;
    }

    size_t folder = beside ? (size_t)(strrchr(from, '/') - from) + 1 : 0;
    char *name = allocate(folder + import.length + 1);
    memcpy(name, from, folder);
    memcpy(name + folder, import.name, import.length);
    name[folder + import.length] = 0;
    uint64_t hash = hash_of(name);

    if (is_new(headers, name, hash)) {
        add(headers, name, hash, !beside ? path_from(from, name) : exists(name) ? duplicate(name) : NULL);
    }
}

// Whether a part of a condition is only true in Objective-C. Every macro of Apple for that has OBJC in its name.
static bool needs_objc(const char *text, size_t length) {
    static const char defined[] = "defined";
    size_t start = 0;

    while (start < length && strchr(" \t(", text[start])) {
        start++;
    }

    if (length - start >= sizeof defined && memcmp(text + start, defined, sizeof defined - 1) == 0) {
        start += sizeof defined - 1;

        while (start < length && strchr(" \t(", text[start])) {
            start++;
        }
    }

    size_t end = start;
    bool objc = false;

    while (end < length && in_word(text[end])) {
        objc = objc || (length - end >= 4 && memcmp(text + end, "OBJC", 4) == 0);
        end++;
    }

    objc = objc || (end - start == 1 && text[start] == '0');

    while (end < length && strchr(" \t)\r", text[end])) {
        end++;
    }

    return objc && end == length;
}

static Branch branch_of(const char *text, size_t length) {
    bool skipped = true;
    bool any = false;

    if (length > 0 && *text == '!') {
        return needs_objc(text + 1, length - 1) ? BRANCH_TAKEN : BRANCH_POSSIBLE;
    }

    for (size_t start = 0, i = 0; i <= length; i++) {
        bool or = i + 1 < length && text[i] == '|' && text[i + 1] == '|';
        bool and = i + 1 < length && text[i] == '&' && text[i + 1] == '&';

        if (i < length && !or && !and) {
            continue;
        }

        any = any || needs_objc(text + start, i - start);

        if (!and) {
            skipped = skipped && any;
            any = false;
        }

        start = i + 2;
        i++;
    }

    return skipped ? BRANCH_SKIPPED : BRANCH_POSSIBLE;
}

static bool is_word(const char *text, size_t length, const char *word) {
    return strlen(word) == length && memcmp(text, word, length) == 0;
}

// Goes into or out of a condition. Returns false for any other directive.
static bool branch(const char *text, size_t length, Branch *branches, size_t *depth) {
    size_t size = 0;

    while (size < length && in_word(text[size])) {
        size++;
    }

    size_t start = skip_spaces(text, length, size);
    size_t end = start;

    while (end < length && !(text[end] == '/' && end + 1 < length && (text[end + 1] == '/' || text[end + 1] == '*'))) {
        end++;
    }

    const char *condition = text + start;
    size_t left = end - start;
    Branch *now = &branches[*depth];

    if (is_word(text, size, "if") || is_word(text, size, "ifdef") || is_word(text, size, "ifndef")) {
        if (*depth + 1 < DEPTH_LIMIT) {
            bool not = is_word(text, size, "ifndef");
            Branch found = not ? (needs_objc(condition, left) ? BRANCH_TAKEN : BRANCH_POSSIBLE)
                               : branch_of(condition, left);
            branches[++*depth] = *now == BRANCH_SKIPPED || *now == BRANCH_PAST ? BRANCH_PAST : found;
        }
    } else if (is_word(text, size, "elif")) {
        *now = *now == BRANCH_TAKEN || *now == BRANCH_PAST ? BRANCH_PAST : branch_of(condition, left);
    } else if (is_word(text, size, "else")) {
        *now = *now == BRANCH_SKIPPED ? BRANCH_TAKEN : *now == BRANCH_POSSIBLE ? BRANCH_POSSIBLE : BRANCH_PAST;
    } else if (is_word(text, size, "endif")) {
        *depth -= *depth > 0;
    } else {
        return false;
    }

    return true;
}

static size_t end_of_line(const char *text, size_t length, size_t offset) {
    while (offset < length && text[offset] != '\n') {
        size_t next = text[offset] == '/' ? skip_quiet(text, length, offset) : offset;
        offset = next > offset ? next : offset + 1 + (text[offset] == '\\');
    }

    return offset < length ? offset : length;
}

bool fails_in_c(const char *text, size_t length, Imports *imports) {
    Branch branches[DEPTH_LIMIT] = {BRANCH_TAKEN};
    size_t depth = 0;

    for (size_t i = 0; i < length;) {
        bool read = branches[depth] == BRANCH_TAKEN || branches[depth] == BRANCH_POSSIBLE;

        if (text[i] == '#') {
            size_t start = skip_spaces(text, length, i + 1);
            size_t end = end_of_line(text, length, start);
            Import import;

            if (!branch(text + start, end - start, branches, &depth) && read &&
                read_import(text + start, end - start, &import)) {
                imports_add(imports, import);
            }

            i = end;
        } else if (text[i] == '@' && read && begins_objc(text + i + 1, length - i - 1)) {
            return true;
        } else {
            size_t next = skip_quiet(text, length, i);
            i = next > i ? next : i + 1;
        }
    }

    return false;
}

static Framework read_from(char *path, const char *name) {
    Headers headers = {0};
    Framework found = FRAMEWORK_C;
    add(&headers, duplicate(name), hash_of(name), path);

    for (size_t i = 0; i < headers.count && found == FRAMEWORK_C; i++) {
        const char *header = headers.items[i].path;
        char *text;
        size_t length;
        FileStamp stamp;
        char error[ERROR_LIMIT];

        if (header && platform_read(header, &text, &length, &stamp, error)) {
            Imports imports = {0};
            found = fails_in_c(text, length, &imports) ? FRAMEWORK_OBJC : FRAMEWORK_C;

            for (size_t j = 0; j < imports.count; j++) {
                add_import(&headers, header, imports.items[j]);
            }

            free(imports.items);
            free(text);
        }
    }

    for (size_t i = 0; i < headers.count; i++) {
        free(headers.items[i].name);
        free(headers.items[i].path);
    }

    free(headers.items);

    return found;
}

void framework_read(const char *name) {
    if (framework_known(name, strlen(name)) != FRAMEWORK_UNREAD) {
        return;
    }

    char *folders[FRAMEWORK_FOLDERS];
    int count = platform_frameworks(folders);
    bool exists = false;
    char *path = NULL;

    for (int i = 0; i < count; i++) {
        char *framework = path ? NULL : path_in(folders[i], strlen(folders[i]), name, false);
        path = framework ? path_in(folders[i], strlen(folders[i]), name, true) : path;
        exists = exists || framework;
        free(framework);
        free(folders[i]);
    }

    // Most names with a slash are of other libraries, which can have thousands of headers.
    size_t length = exists ? strlen(name) : strcspn(name, "/") + 1;
    remember(name, length, path ? read_from(path, name) : FRAMEWORK_C);
}
