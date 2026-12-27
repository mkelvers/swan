#include "project.h"

#include "editor/text/allocate.h"
#include "language/syntax/languages.h"
#include "sides.h"
#include "workspace.h"

#include <string.h>

enum { PATH_LIMIT = 20000, SIZE_LIMIT = 4 * 1024 * 1024, FOUND_LIMIT = 300, AHEAD_LIMIT = 2000 };

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} Strings;

typedef struct {
    char *folder;
    bool deep; // Also what is in the folders in it.
    char *name; // NULL if only the headers matter.
    Strings paths; // In the order of their names, without the folders.
    Strings includes; // Each begins with its quote or <.
    Strings headers; // Options for the folders that an #include counts from.
    ServerFile *files; // Without their texts.
    size_t file_count;
    ProjectFile *found;
    size_t found_count;
} Search;

static struct {
    Search *latest; // The one that somebody waits for.
    void (*found)(const ProjectFile *files, size_t count);
    char *folder; // The one that the headers are of.
    char *sought; // The one that they are being looked for in.
    Strings headers;
    ServerFile *files;
    size_t file_count;
} project;

static void add(Strings *strings, char *item) {
    if (strings->count == strings->capacity) {
        strings->capacity = 2 * strings->capacity + 16;
        strings->items = reallocate(strings->items, strings->capacity * sizeof *strings->items);
    }

    strings->items[strings->count++] = item;
}

static void free_strings(Strings *strings) {
    for (size_t i = 0; i < strings->count; i++) {
        free(strings->items[i]);
    }

    free(strings->items);
    *strings = (Strings){0};
}

static void free_files(ServerFile *files, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free((char *)files[i].path);
    }

    free(files);
}

static char *part(const char *text, size_t length) {
    char *copy = memcpy(allocate(length + 1), text, length);
    copy[length] = 0;

    return copy;
}

static int by_text(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int by_name(const void *a, const void *b) {
    const char *x = *(char *const *)a;
    const char *y = *(char *const *)b;
    int names = strcmp(name_of(x), name_of(y));

    return names != 0 ? names : strcmp(x, y);
}

static size_t depth_of(const char *path) {
    size_t depth = 0;

    for (; *path; path++) {
        depth += *path == '/';
    }

    return depth;
}

// Two headers can have the same name, and then the one nearest to the top is the more likely one.
static int by_depth(const void *a, const void *b) {
    size_t x = depth_of(*(char *const *)a);
    size_t y = depth_of(*(char *const *)b);

    return x != y ? (x < y ? -1 : 1) : by_text(a, b);
}

static void keep_different(Strings *strings) {
    size_t kept = 0;

    for (size_t i = 0; i < strings->count; i++) {
        if (kept > 0 && strcmp(strings->items[kept - 1], strings->items[i]) == 0) {
            free(strings->items[i]);
        } else {
            strings->items[kept++] = strings->items[i];
        }
    }

    strings->count = kept;
}

static bool is_for_clang(const char *path) {
    const Language *language = language_for(path);

    return language && language_for_clang(language);
}

static bool holds(const char *folder, const char *path) {
    size_t length = strlen(folder);
    length -= length > 0 && folder[length - 1] == '/';

    return strncmp(path, folder, length) == 0 && path[length] == '/';
}

static bool first_visit(Strings *visited, char *target) {
    size_t low = 0;
    size_t high = visited->count;

    while (low < high) {
        size_t middle = (low + high) / 2;
        int order = strcmp(target, visited->items[middle]);

        if (order == 0) {
            free(target);
            return false;
        }

        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }

    size_t moved = visited->count - low;
    add(visited, target);
    memmove(visited->items + low + 1, visited->items + low, moved * sizeof(char *));
    visited->items[low] = target;
    return true;
}

static void list_files(Search *search) {
    Strings visited = {0};
    Strings folders = {0};
    char error[ERROR_LIMIT];
    char *root = platform_resolve(search->folder);

    if (root) {
        add(&visited, root);
        add(&folders, duplicate(search->folder));
    }

    for (size_t i = 0; i < folders.count; i++) {
        FolderEntry *entries;
        size_t count;

        if (!platform_list(folders.items[i], &entries, &count, error)) {
            continue;
        }

        for (size_t j = 0; j < count; j++) {
            char *path = path_join(folders.items[i], entries[j].name);
            bool wanted = *entries[j].name != '.';
            bool folder = entries[j].folder;
            bool scan = folder ? search->deep && folders.count < PATH_LIMIT
                               : search->paths.count < PATH_LIMIT && is_for_clang(path);
            char *target = wanted && scan ? platform_resolve(path) : NULL;

            if (!target || !holds(root, target)) {
                free(target);
                free(path);
            } else if (folder) {
                if (first_visit(&visited, target)) {
                    add(&folders, path);
                } else {
                    free(path);
                }
            } else {
                free(target);
                add(&search->paths, path);
            }

            free(entries[j].name);
        }

        free(entries);
    }

    free_strings(&visited);
    free_strings(&folders);
    qsort(search->paths.items, search->paths.count, sizeof(char *), by_name);
}

static bool in_word(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || byte == '_' ||
           (unsigned char)byte >= 0x80;
}

// Where a comment, a string or a character that begins at the offset ends, or the offset itself.
static size_t skip_quiet(const char *text, size_t length, size_t offset) {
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

// What only comments and strings mention isn't used there. Common words are in most files that way.
static bool has_word(const char *text, size_t length, const char *word) {
    size_t size = strlen(word);

    for (size_t i = 0; i < length;) {
        size_t next = skip_quiet(text, length, i);

        if (next > i) {
            i = next;
            continue;
        }

        size_t end = i;

        while (end < length && in_word(text[end])) {
            end++;
        }

        if (end - i == size && memcmp(text + i, word, size) == 0) {
            return true;
        }

        i = end > i ? end : i + 1;
    }

    return false;
}

static const char *skip_spaces(const char *text, const char *end) {
    while (text < end && (*text == ' ' || *text == '\t')) {
        text++;
    }

    return text;
}

static bool begins_with(const char *text, const char *end, const char *word) {
    size_t length = strlen(word);

    return (size_t)(end - text) >= length && memcmp(text, word, length) == 0;
}

static void read_includes(Strings *includes, const char *text, size_t length) {
    const char *end = text + length;

    for (const char *line = text; line < end; line++) {
        const char *next = memchr(line, '\n', (size_t)(end - line));
        const char *stop = next ? next : end;
        const char *at = skip_spaces(line, stop);
        line = stop;

        if (at == stop || *at != '#') {
            continue;
        }

        at = skip_spaces(at + 1, stop);

        // Objective-C has its own word for it.
        const char *word = begins_with(at, stop, "import") ? "import" : "include";

        if (!begins_with(at, stop, word)) {
            continue;
        }

        at = skip_spaces(at + strlen(word), stop);

        if (at == stop || (*at != '"' && *at != '<')) {
            continue;
        }

        const char *close = memchr(at + 1, *at == '"' ? '"' : '>', (size_t)(stop - at - 1));

        if (close && close > at + 1) {
            add(includes, part(at, (size_t)(close - at)));
        }
    }
}

static size_t first_named(const Strings *paths, const char *name) {
    size_t low = 0;
    size_t high = paths->count;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (strcmp(name_of(paths->items[middle]), name) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// A folder with a string.h of its own must not hide the one of the system.
static bool hides_system(const Strings *paths, const char *folder, size_t length) {
    static const char *const names[] = {"assert.h", "complex.h", "ctype.h", "errno.h",  "fcntl.h",  "float.h",
                                        "limits.h", "locale.h",  "math.h",  "setjmp.h", "signal.h", "stdarg.h",
                                        "stdbool.h", "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "string.h",
                                        "threads.h", "time.h",   "unistd.h", "wchar.h", "wctype.h"};

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        for (size_t j = first_named(paths, names[i]); j < paths->count; j++) {
            const char *path = paths->items[j];

            if (strcmp(name_of(path), names[i]) != 0) {
                break;
            }

            if ((size_t)(name_of(path) - path) == length + 1 && memcmp(path, folder, length) == 0) {
                return true;
            }
        }
    }

    return false;
}

static char *option_for(const Strings *paths, char quote, const char *folder, size_t length) {
    // clangd leaves out the uses of what is in a folder of the system, and -idirafter makes it one.
    const char *option = quote == '"' ? "-iquote" : hides_system(paths, folder, length) ? "-idirafter" : "-I";
    size_t size = strlen(option) + length + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s%.*s", option, (int)length, folder);

    return text;
}

static void find_headers(Search *search) {
    qsort(search->includes.items, search->includes.count, sizeof(char *), by_text);
    keep_different(&search->includes);

    for (size_t i = 0; i < search->includes.count; i++) {
        char quote = *search->includes.items[i];
        const char *include = search->includes.items[i] + 1;
        const char *name = name_of(include);

        for (size_t j = first_named(&search->paths, name); j < search->paths.count; j++) {
            const char *path = search->paths.items[j];
            size_t length = strlen(path);
            size_t size = strlen(include);

            if (strcmp(name_of(path), name) != 0) {
                break;
            }

            if (length > size + 1 && path[length - size - 1] == '/' && strcmp(path + length - size, include) == 0) {
                add(&search->headers, option_for(&search->paths, quote, path, length - size - 1));
            }
        }
    }

    qsort(search->headers.items, search->headers.count, sizeof(char *), by_depth);
    keep_different(&search->headers);
}

static void run(void *context) {
    Search *search = context;
    char error[ERROR_LIMIT];
    list_files(search);
    search->files = allocate(search->paths.count * sizeof *search->files);

    for (size_t i = 0; i < search->paths.count; i++) {
        const char *path = search->paths.items[i];
        LoadedFile file;

        if (platform_stamp(path).size > SIZE_LIMIT || !document_load(path, &file, error)) {
            continue;
        }

        search->files[search->file_count++] = (ServerFile){.path = duplicate(path), .stamp = file.stamp};
        read_includes(&search->includes, file.bytes, file.length);

        if (search->name && search->found_count < FOUND_LIMIT && has_word(file.bytes, file.length, search->name)) {
            search->found = reallocate(search->found, (search->found_count + 1) * sizeof *search->found);
            search->found[search->found_count++] = (ProjectFile){duplicate(path), file};
        } else {
            free(file.bytes);
        }
    }

    find_headers(search);
}

static void free_search(Search *search) {
    for (size_t i = 0; i < search->found_count; i++) {
        free(search->found[i].path);
        free(search->found[i].file.bytes);
    }

    free(search->found);
    free_files(search->files, search->file_count);
    free_strings(&search->paths);
    free_strings(&search->includes);
    free_strings(&search->headers);
    free(search->folder);
    free(search->name);
    free(search);
}

// Without a workspace it is the repository. A file in neither has only its own folder, as that can be the home folder.
static char *folder_now(bool *deep) {
    const char *path = app.left.path;
    *deep = true;

    if (workspace_folder() && holds(workspace_folder(), path)) {
        return duplicate(workspace_folder());
    }

    char *folder = duplicate(path);

    for (char *slash; (slash = strrchr(folder, '/')) && slash != folder;) {
        *slash = 0;
        char *mark = path_join(folder, ".git");
        bool found = exists(platform_stamp(mark));
        free(mark);

        if (found) {
            return folder;
        }
    }

    free(folder);
    *deep = false;
    size_t length = (size_t)(name_of(path) - path);

    return part(path, length > 1 ? length - 1 : length);
}

static void share_headers(void) {
    if (server_wants_headers(app.server) && app.left.path && project.folder) {
        bool deep;
        char *folder = folder_now(&deep);

        if (strcmp(folder, project.folder) == 0) {
            server_use_headers(app.server, (const char *const *)project.headers.items, project.headers.count);

            // Indexing 10,000 files took clangd 25 seconds and 1 GB of memory. In a large project every file waits until
            // it matters.
            if (project.file_count <= AHEAD_LIMIT) {
                server_read_ahead(app.server, project.files, project.file_count);
            }
        }

        free(folder);
    }
}

static void done(void *context) {
    Search *search = context;

    // Swan may have stopped, or gone to another project.
    if (project.sought && strcmp(project.sought, search->folder) == 0) {
        free(project.folder);
        project.folder = duplicate(search->folder);
        free_strings(&project.headers);
        project.headers = search->headers;
        search->headers = (Strings){0};
        free_files(project.files, project.file_count);
        project.files = search->files;
        project.file_count = search->file_count;
        search->files = NULL;
        search->file_count = 0;
        share_headers();
    }

    if (project.latest == search) {
        project.latest = NULL;
        project.found(search->found, search->found_count);
    }

    free_search(search);
}

static Search *start(char *folder, bool deep, const char *name) {
    Search *search = allocate(sizeof *search);
    *search = (Search){.folder = folder, .deep = deep, .name = name ? duplicate(name) : NULL};
    free(project.sought);
    project.sought = duplicate(folder);
    platform_background(run, done, search);

    return search;
}

void search_project(const char *name, void (*found)(const ProjectFile *files, size_t count)) {
    bool deep;
    char *folder = folder_now(&deep);
    project.found = found;
    project.latest = start(folder, deep, name);
}

void forget_project_search(void) {
    project.latest = NULL;
}

void share_project(void) {
    if (!server_wants_headers(app.server)) {
        return;
    }

    bool deep;
    char *folder = folder_now(&deep);

    if (project.sought && strcmp(project.sought, folder) == 0) {
        free(folder);
        share_headers();
    } else {
        start(folder, deep, NULL);
    }
}

void stop_project(void) {
    free(project.folder);
    free(project.sought);
    free_strings(&project.headers);
    free_files(project.files, project.file_count);
    memset(&project, 0, sizeof project);
}
