#include "frameworks.h"

#include "editor/text/allocate.h"
#include "headers.h"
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
    BRANCH_SKIPPED, // C doesn't get there. The first three also say how true a condition is in C.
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

typedef struct {
    const char *text;
    size_t length;
    size_t at;
    int nested;
} Condition;

static bool read_sign(Condition *condition, const char *sign) {
    size_t at = skip_spaces(condition->text, condition->length, condition->at);
    size_t size = strlen(sign);
    bool found = condition->length - at >= size && memcmp(condition->text + at, sign, size) == 0;
    condition->at = found ? at + size : at;

    return found;
}

static size_t read_word(Condition *condition, const char **word) {
    size_t start = skip_spaces(condition->text, condition->length, condition->at);
    condition->at = start;
    *word = condition->text + start;

    while (condition->at < condition->length && in_word(condition->text[condition->at])) {
        condition->at++;
    }

    return condition->at - start;
}

static bool is_word(const char *text, size_t length, const char *word) {
    return strlen(word) == length && memcmp(text, word, length) == 0;
}

// Every macro of Apple that is only there in Objective-C has OBJC in its name.
static Branch branch_for(const char *word, size_t length) {
    for (size_t i = 0; i + 4 <= length; i++) {
        if (memcmp(word + i, "OBJC", 4) == 0) {
            return BRANCH_SKIPPED;
        }
    }

    return is_word(word, length, "0") ? BRANCH_SKIPPED : is_word(word, length, "1") ? BRANCH_TAKEN : BRANCH_POSSIBLE;
}

static Branch read_condition(Condition *condition);

static Branch read_part(Condition *condition) {
    Branch found;

    if (condition->nested == DEPTH_LIMIT) {
        condition->at = condition->length;
        return BRANCH_POSSIBLE;
    }

    if (read_sign(condition, "!")) {
        condition->nested++;
        found = BRANCH_TAKEN - read_part(condition);
        condition->nested--;

        return found;
    }

    if (read_sign(condition, "(")) {
        condition->nested++;
        found = read_condition(condition);
        condition->nested--;
        read_sign(condition, ")");
    } else {
        const char *word;
        size_t length = read_word(condition, &word);

        if (is_word(word, length, "defined")) {
            bool inside = read_sign(condition, "(");
            length = read_word(condition, &word);

            if (inside) {
                read_sign(condition, ")");
            }
        }

        found = branch_for(word, length);
    }

    // What else there is, such as a comparison, isn't worked out.
    for (size_t inside = 0;; condition->at++) {
        size_t at = skip_spaces(condition->text, condition->length, condition->at);
        const char *rest = condition->text + at;
        bool pair = condition->length - at >= 2 && (memcmp(rest, "&&", 2) == 0 || memcmp(rest, "||", 2) == 0);
        condition->at = at;

        if (at == condition->length || (inside == 0 && (pair || *rest == ')'))) {
            return found;
        }

        inside += *rest == '(';
        inside -= *rest == ')';
        found = BRANCH_POSSIBLE;
    }
}

static Branch read_all_of(Condition *condition) {
    Branch found = read_part(condition);

    while (read_sign(condition, "&&")) {
        Branch part = read_part(condition);
        found = part < found ? part : found;
    }

    return found;
}

static Branch read_condition(Condition *condition) {
    Branch found = read_all_of(condition);

    while (read_sign(condition, "||")) {
        Branch part = read_all_of(condition);
        found = part > found ? part : found;
    }

    return found;
}

// Goes into or out of a condition. Returns false for any other directive.
static bool branch(const char *text, size_t length, Branch *branches, size_t *depth) {
    Condition condition = {text, length, 0, 0};
    const char *word;
    size_t size = read_word(&condition, &word);
    Branch *now = &branches[*depth];

    if (is_word(word, size, "if") || is_word(word, size, "ifdef") || is_word(word, size, "ifndef")) {
        if (*depth + 1 < DEPTH_LIMIT) {
            Branch found = read_condition(&condition);
            found = is_word(word, size, "ifndef") ? BRANCH_TAKEN - found : found;
            branches[++*depth] = *now == BRANCH_SKIPPED || *now == BRANCH_PAST ? BRANCH_PAST : found;
        }
    } else if (is_word(word, size, "elif")) {
        *now = *now == BRANCH_TAKEN || *now == BRANCH_PAST ? BRANCH_PAST : read_condition(&condition);
    } else if (is_word(word, size, "else")) {
        *now = *now == BRANCH_SKIPPED ? BRANCH_TAKEN : *now == BRANCH_POSSIBLE ? BRANCH_POSSIBLE : BRANCH_PAST;
    } else if (is_word(word, size, "endif")) {
        *depth -= *depth > 0;
    } else {
        return false;
    }

    return true;
}

// Copies a directive without its comments, and as one line. Returns where it ends.
static size_t copy_directive(const char *text, size_t length, size_t offset, char *line, size_t *size) {
    *size = 0;

    while (offset < length && text[offset] != '\n') {
        size_t end = offset + 1 < length && text[offset + 1] == '\r' ? offset + 2 : offset + 1;

        if (text[offset] == '\\' && end < length && text[end] == '\n') {
            offset = end + 1;
            continue;
        }

        size_t next = skip_quiet(text, length, offset);
        bool blank = text[offset] == '\r' || (text[offset] == '/' && next > offset);
        // A quote that isn't closed ends with the line.
        next -= next > offset && text[next - 1] == '\n';
        next = next > offset ? next : offset + 1;

        if (blank) {
            line[(*size)++] = ' ';
        } else {
            memcpy(line + *size, text + offset, next - offset);
            *size += next - offset;
        }

        offset = next;
    }

    return offset;
}

// Returns true if C can't read it. What it imports is added, as that can be the reason too.
static bool fails_in_c(const char *path, const char *text, size_t length, Headers *headers) {
    Branch branches[DEPTH_LIMIT] = {BRANCH_TAKEN};
    size_t depth = 0;
    char *line = allocate(length);
    bool fails = false;

    for (size_t i = 0; i < length && !fails;) {
        bool read = branches[depth] == BRANCH_TAKEN || branches[depth] == BRANCH_POSSIBLE;

        if (text[i] == '#') {
            size_t size;
            Import import;
            i = copy_directive(text, length, i + 1, line, &size);

            if (!branch(line, size, branches, &depth) && read && read_import(line, size, &import)) {
                add_import(headers, path, import);
            }
        } else if (text[i] == '@' && read && begins_objc(text + i + 1, length - i - 1)) {
            fails = true;
        } else {
            size_t next = skip_quiet(text, length, i);
            i = next > i ? next : i + 1;
        }
    }

    free(line);

    return fails;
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
            found = fails_in_c(header, text, length, &headers) ? FRAMEWORK_OBJC : FRAMEWORK_C;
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
