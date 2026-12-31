#include "project.h"

#include "documents/document.h"
#include "documents/following.h"
#include "editor/text/allocate.h"
#include "git/ignored.h"
#include "language/syntax/languages.h"
#include "sides.h"
#include "workspace.h"

#include <string.h>

enum { SIZE_LIMIT = 4 * 1024 * 1024, AHEAD_LIMIT = 2000 };
// The project is searched in parts of so many files, and the headers come from the first one alone. All of Linux would
// give clangd 3,800 folders to look for each header in.
#ifndef SEARCH_PART
#define SEARCH_PART 20000
#endif

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} Strings;

typedef struct {
    char *folder;
    bool deep; // Also what is in the folders in it.
    char *name; // NULL if only the headers matter.
    char *open; // The server has this file already, however large it is.
    char *root; // The folder without links.
    Strings visited; // Without links too, in order.
    Strings folders;
    size_t next_folder;
    IgnoredPaths ignored; // The server never hears of these files, but the others can include them.
    Strings ignored_folders;
    Strings ignored_paths;
    Strings other_names; // Of folders that are visited already.
    bool later; // The headers are known already.
    Strings paths; // Of this part, in the order of their names, without the folders.
    Strings files; // The same without links to folders, as clangd's index drops what it reads through one.
    Strings includes; // Each begins with its quote or <.
    Strings headers; // Options for the folders that an #include counts from.
    Strings hiding; // Folders with a header that would take the place of one of the system.
    Strings compilers; // Folders with the headers of each version of clang.
    Strings hidden; // Headers of the project that one of the system takes the place of.
    Strings hidden_folders; // The one of each, where the #include counts from.
    Strings ignored_read;
    ServerFile *read;
    size_t read_count;
    ServerFile *found;
    size_t found_count;
    bool left_out; // The list may miss uses.
} Search;

static struct {
    Search *latest; // The one that somebody waits for.
    void (*found)(FoundFiles found);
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

static void begin(Search *search) {
    search->root = platform_resolve(search->folder);

    if (search->root) {
        add(&search->visited, duplicate(search->root));
        add(&search->folders, duplicate(search->folder));
        ignored_add(&search->ignored, search->root);
    }

    char *open = real_place(search->open);
    free(search->open);
    search->open = open;
}

static bool has_more(const Search *search) {
    return search->next_folder < search->folders.count;
}

static bool is_repository(const FolderEntry *entries, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(entries[i].name, ".git") == 0) {
            return true;
        }
    }

    return false;
}

static bool is_inside(const Search *search, const char *target, bool folder) {
    return holds(search->root, target) || (folder && strcmp(search->root, target) == 0);
}

static void add_entry(Search *search, const char *parent, const char *real_parent, bool ignored,
                      const FolderEntry *entry) {
    char *path = path_join(parent, entry->name);
    bool wanted = *entry->name != '.' && (entry->folder ? search->deep : is_for_clang(path));
    char *target = wanted ? platform_resolve(path) : NULL;

    if (!target || !is_inside(search, target, entry->folder)) {
        search->left_out = search->left_out || (wanted && !ignored && !target && !platform_is_missing(path));
        free(target);
        free(path);
        return;
    }

    ignored = ignored || ignored_holds(&search->ignored, target);

    if (!entry->folder) {
        free(target);
        add(ignored ? &search->ignored_paths : &search->paths, path);

        if (!ignored) {
            add(&search->files, path_join(real_parent, entry->name));
        }
    } else if (first_visit(&search->visited, target)) {
        add(ignored ? &search->ignored_folders : &search->folders, path);
    } else {
        add(&search->other_names, path);
    }
}

static void list_folder(Search *search, const char *folder, bool ignored) {
    char error[ERROR_LIMIT];
    FolderEntry *entries;
    size_t count;

    if (!platform_list(folder, &entries, &count, error)) {
        search->left_out = search->left_out || (!ignored && !platform_is_missing(folder));
        return;
    }

    char *resolved = platform_resolve(folder);
    const char *real = resolved ? resolved : folder;

    if (!ignored && is_repository(entries, count) && strcmp(real, search->root) != 0) {
        ignored_add(&search->ignored, real);
    }

    for (size_t i = 0; i < count; i++) {
        add_entry(search, folder, real, ignored, &entries[i]);
        free(entries[i].name);
    }

    free(entries);
    free(resolved);
}

static void list_files(Search *search) {
    size_t end = search->next_folder + SEARCH_PART;

    while (has_more(search) && search->next_folder < end && search->paths.count < SEARCH_PART) {
        list_folder(search, search->folders.items[search->next_folder++], false);
    }

    qsort(search->paths.items, search->paths.count, sizeof(char *), by_name);
    qsort(search->files.items, search->files.count, sizeof(char *), by_name);
}

static void list_ignored(Search *search) {
    const Strings *folders = &search->ignored_folders;
    size_t listed = 0;

    for (size_t i = 0; i < folders->count && i < SEARCH_PART && search->ignored_paths.count < SEARCH_PART; i++) {
        list_folder(search, folders->items[i], true);
        listed++;
    }

    search->left_out = search->left_out || listed < folders->count;
    qsort(search->ignored_paths.items, search->ignored_paths.count, sizeof(char *), by_name);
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
        bool number = text[i] >= '0' && text[i] <= '9';

        // As in 1'000.
        while (end < length && (in_word(text[end]) || (number && text[end] == '\''))) {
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

static void add_option(Search *search, const char *option, const char *value, size_t length) {
    size_t size = strlen(option) + length + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s%.*s", option, (int)length, value);
    add(&search->headers, text);
}

static void read_ignored(Search *search, const char *path) {
    char error[ERROR_LIMIT];
    LoadedFile file;

    if (first_visit(&search->ignored_read, duplicate(path)) && platform_stamp(path).size <= SIZE_LIMIT &&
        document_load(path, &file, error)) {
        read_includes(&search->includes, file.bytes, file.length);
        free(file.bytes);
    }
}

static bool is_named(const Strings *paths, size_t index, const char *name) {
    return index < paths->count && strcmp(name_of(paths->items[index]), name) == 0;
}

static bool ends_with(const char *path, const char *name) {
    size_t length = strlen(path);
    size_t size = strlen(name);

    return length > size + 1 && path[length - size - 1] == '/' && strcmp(path + length - size, name) == 0;
}

static bool is_ignored(const Search *search, const char *path) {
    char *target = platform_resolve(path);
    bool ignored = target && ignored_holds(&search->ignored, target);
    free(target);

    return ignored;
}

static void find_by_first_names(const Search *search, const char *include, bool ignored, Strings *found) {
    const Strings *paths = ignored ? &search->ignored_paths : &search->paths;
    const char *name = name_of(include);

    for (size_t i = first_named(paths, name); is_named(paths, i, name); i++) {
        if (ends_with(paths->items[i], include)) {
            add(found, duplicate(paths->items[i]));
        }
    }
}

static void find_by_other_names(const Search *search, const char *include, bool ignored, Strings *found) {
    const Strings *names = &search->other_names;

    for (const char *slash = strchr(include, '/'); slash; slash = strchr(slash + 1, '/')) {
        char *folder = part(include, (size_t)(slash - include));
        const char *name = name_of(folder);

        for (size_t i = first_named(names, name); is_named(names, i, name); i++) {
            char *path = path_join(names->items[i], slash + 1);

            if (ends_with(names->items[i], folder) && exists(platform_stamp(path)) &&
                is_ignored(search, path) == ignored) {
                add(found, path);
            } else {
                free(path);
            }
        }

        free(folder);
    }
}

static size_t length_before(const char *path, const char *include) {
    return strlen(path) - strlen(include) - 1;
}

static void find_hiding(Search *search) {
    const char *name;

    for (int i = 0; (name = clang_setting("system_headers", i)); i++) {
        Strings found = {0};

        for (int ignored = 0; ignored < 2; ignored++) {
            find_by_first_names(search, name, ignored, &found);
            find_by_other_names(search, name, ignored, &found);
        }

        for (size_t j = 0; j < found.count; j++) {
            add(&search->hiding, part(found.items[j], length_before(found.items[j], name)));
        }

        free_strings(&found);
    }

    qsort(search->hiding.items, search->hiding.count, sizeof(char *), by_text);
    keep_different(&search->hiding);
}

static bool hides_system(const Search *search, const char *path, size_t length) {
    char *folder = part(path, length);
    bool hides = bsearch(&folder, search->hiding.items, search->hiding.count, sizeof(char *), by_text);
    free(folder);

    return hides;
}

static bool is_listed(const char *include) {
    const char *name;

    for (int i = 0; (name = clang_setting("system_headers", i)); i++) {
        if (strcmp(name, include) == 0) {
            return true;
        }
    }

    return false;
}

static bool is_in(const char *folder, const char *include) {
    char *path = path_join(folder, include);
    bool has = exists(platform_stamp(path));
    free(path);

    return has;
}

static bool system_has(const char *include) {
    bool has = is_listed(include);
    const char *folder;

    for (int i = 0; !has && (folder = clang_setting("system_folders", i)); i++) {
        has = is_in(folder, include);
    }

    return has;
}

static void find_compilers(Search *search) {
    const char *folder;

    for (int i = 0; (folder = clang_setting("compiler_folders", i)); i++) {
        char error[ERROR_LIMIT];
        FolderEntry *versions;
        size_t count;

        if (!platform_list(folder, &versions, &count, error)) {
            continue;
        }

        for (size_t j = 0; j < count; j++) {
            char *version = path_join(folder, versions[j].name);
            add(&search->compilers, path_join(version, "include"));
            free(version);
            free(versions[j].name);
        }

        free(versions);
    }
}

static bool compiler_has(const Search *search, const char *include) {
    bool has = false;

    for (size_t i = 0; !has && i < search->compilers.count; i++) {
        has = is_in(search->compilers.items[i], include);
    }

    return has;
}

static bool framework_has(const char *include) {
    const char *slash = strchr(include, '/');

    if (!slash) {
        return false;
    }

    size_t size = strlen(include) + sizeof ".framework/Headers";
    char *inside = allocate(size);
    snprintf(inside, size, "%.*s.framework/Headers%s", (int)(slash - include), include, slash);
    bool has = false;
    const char *folder;

    for (int i = 0; !has && (folder = clang_setting("framework_folders", i)); i++) {
        has = is_in(folder, inside);
    }

    free(inside);

    return has;
}

static bool has_sought(const Search *search, const char *path) {
    char error[ERROR_LIMIT];
    LoadedFile file;

    if (!document_load(path, &file, error)) {
        return true;
    }

    bool has = has_word(file.bytes, file.length, search->name);
    free(file.bytes);

    return has;
}

static void add_header(Search *search, char quote, const char *path, const char *include, bool first_name) {
    size_t length = length_before(path, include);

    if (quote == '"') {
        add_option(search, "-iquote", path, length);
    } else if (hides_system(search, path, length) || !first_name) {
        add_option(search, "-idirafter", path, length);
        bool in_system = system_has(include);

        if (!in_system) {
            // Otherwise it counts as one of the system, and clangd leaves out the uses of its macros.
            add_option(search, "--no-system-header-prefix=", include, strlen(include));
        }

        if (search->name && (in_system || compiler_has(search, include) || framework_has(include))) {
            add(&search->hidden, duplicate(path));
            add(&search->hidden_folders, part(path, length));
        }
    } else {
        add_option(search, "-I", path, length);
    }
}

static void find_header(Search *search, const char *quoted, bool ignored, size_t *nearest) {
    size_t limit = *nearest;
    Strings found = {0};
    find_by_first_names(search, quoted + 1, ignored, &found);
    size_t first_names = found.count;
    find_by_other_names(search, quoted + 1, ignored, &found);

    for (size_t i = 0; i < found.count; i++) {
        const char *path = found.items[i];
        size_t depth = depth_of(path);

        if (depth > limit) {
            continue;
        }

        add_header(search, *quoted, path, quoted + 1, i < first_names);
        *nearest = depth < *nearest ? depth : *nearest;

        if (ignored) {
            read_ignored(search, path);
        }
    }

    free_strings(&found);
}

static bool is_searched_first(const Strings *headers, const char *folder) {
    for (size_t i = 0; i < headers->count; i++) {
        if (strncmp(headers->items[i], "-I", 2) == 0 && strcmp(headers->items[i] + 2, folder) == 0) {
            return true;
        }
    }

    return false;
}

// Clang searches a folder with both options last.
static void keep_first_places(Strings *headers) {
    const char *last = "-idirafter";
    Strings kept = {0};

    for (size_t i = 0; i < headers->count; i++) {
        const char *option = headers->items[i];

        if (strncmp(option, last, strlen(last)) != 0 || !is_searched_first(headers, option + strlen(last))) {
            add(&kept, duplicate(option));
        }
    }

    free_strings(headers);
    *headers = kept;
}

static void find_headers(Search *search) {
    qsort(search->other_names.items, search->other_names.count, sizeof(char *), by_name);
    find_hiding(search);

    if (search->name) {
        find_compilers(search);
    }

    // An ignored header can include more of them.
    while (search->includes.count > 0) {
        Strings includes = search->includes;
        search->includes = (Strings){0};
        qsort(includes.items, includes.count, sizeof(char *), by_text);
        keep_different(&includes);

        for (size_t i = 0; i < includes.count; i++) {
            size_t nearest = SIZE_MAX;
            find_header(search, includes.items[i], false, &nearest);
            find_header(search, includes.items[i], true, &nearest);
        }

        free_strings(&includes);
    }

    qsort(search->headers.items, search->headers.count, sizeof(char *), by_depth);
    keep_different(&search->headers);
    keep_first_places(&search->headers);

    for (size_t i = 0; !search->left_out && i < search->hidden.count; i++) {
        const char *path = search->hidden.items[i];
        const char *folder = search->hidden_folders.items[i];
        // By any other name the project can mean its own, and what clangd misses there can break the code of every use.
        bool meant = !is_listed(path + strlen(folder) + 1);
        search->left_out = !is_searched_first(&search->headers, folder) && (meant || has_sought(search, path));
    }
}

static void add_file(ServerFile **files, size_t *count, const char *path, FileStamp stamp) {
    *files = reallocate(*files, (*count + 1) * sizeof **files);
    (*files)[(*count)++] = (ServerFile){duplicate(path), stamp};
}

static void read_file(Search *search, const char *path) {
    char error[ERROR_LIMIT];
    LoadedFile file;
    bool large = platform_stamp(path).size > SIZE_LIMIT;

    if (large && !search->name) {
        return;
    }

    if (!document_load(path, &file, error)) {
        search->left_out = search->left_out || !platform_is_missing(path);
        return;
    }

    bool found = search->name && has_word(file.bytes, file.length, search->name);

    if (large) {
        search->left_out = search->left_out || (found && strcmp(path, search->open) != 0);
        free(file.bytes);
        return;
    }

    if (found) {
        add_file(&search->found, &search->found_count, path, file.stamp);
    }

    if (!search->later) {
        add_file(&search->read, &search->read_count, path, file.stamp);
        read_includes(&search->includes, file.bytes, file.length);
    }

    free(file.bytes);
}

static void run(void *context) {
    Search *search = context;

    if (!search->later) {
        begin(search);
    }

    list_files(search);

    // A header can be in a folder that the first part doesn't know, and clangd says nothing about what it misses.
    size_t unknown = search->paths.count + search->other_names.count + search->ignored_paths.count +
                     search->ignored_folders.count;
    search->left_out = search->left_out || (search->later && unknown > 0);

    for (size_t i = 0; i < search->files.count; i++) {
        read_file(search, search->files.items[i]);
    }

    if (!search->later) {
        list_ignored(search);
        find_headers(search);
    }
}

static void free_part(Search *search) {
    free_files(search->found, search->found_count);
    free_files(search->read, search->read_count);
    free_strings(&search->paths);
    free_strings(&search->files);
    free_strings(&search->other_names);
    free_strings(&search->includes);
    free_strings(&search->headers);
    free_strings(&search->hiding);
    free_strings(&search->compilers);
    free_strings(&search->hidden);
    free_strings(&search->hidden_folders);
    free_strings(&search->ignored_folders);
    free_strings(&search->ignored_paths);
    free_strings(&search->ignored_read);
    search->found = NULL;
    search->found_count = 0;
    search->read = NULL;
    search->read_count = 0;
}

static void free_search(Search *search) {
    free_part(search);
    free_strings(&search->visited);
    free_strings(&search->folders);
    ignored_free(&search->ignored);
    free(search->root);
    free(search->folder);
    free(search->name);
    free(search->open);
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

static void use_headers(Search *search) {
    free(project.folder);
    project.folder = duplicate(search->folder);
    free_strings(&project.headers);
    project.headers = search->headers;
    search->headers = (Strings){0};
    free_files(project.files, project.file_count);
    project.files = search->read;
    project.file_count = search->read_count;
    search->read = NULL;
    search->read_count = 0;
    share_headers();
}

static void done(void *context) {
    Search *search = context;

    // Swan may have stopped, or gone to another project.
    if (!search->later && project.sought && strcmp(project.sought, search->folder) == 0) {
        use_headers(search);
    }

    if (project.latest == search) {
        project.latest = has_more(search) ? search : NULL;
        project.found((FoundFiles){search->found, search->found_count, has_more(search), search->left_out});
    }

    // The answer can have led somewhere else.
    if (project.latest == search) {
        free_part(search);
        search->later = true;
        platform_background(run, done, search);
    } else {
        free_search(search);
    }
}

static Search *start(char *folder, bool deep, const char *name) {
    Search *search = allocate(sizeof *search);
    *search = (Search){
        .folder = folder,
        .deep = deep,
        .name = name ? duplicate(name) : NULL,
        .open = duplicate(app.left.path),
    };
    free(project.sought);
    project.sought = duplicate(folder);
    platform_background(run, done, search);

    return search;
}

void search_project(const char *name, void (*found)(FoundFiles found)) {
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
