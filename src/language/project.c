#include "project.h"

#include "documents/opening.h"
#include "documents/tabs.h"
#include "editor/text/allocate.h"
#include "language/syntax/project_headers.h"
#include "references.h"
#include "sides.h"
#include "workspace.h"

#include <math.h>
#include <string.h>

enum { PATH_LIMIT = 20000, SIZE_LIMIT = 4 * 1024 * 1024, FOUND_LIMIT = 300, AHEAD_LIMIT = 2000 };
#define REST_SECONDS 0.5
#define REST_SHARE 20 // How much longer it rests than it worked.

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
    Strings options; // For the folders that an #include counts from.
    ProjectHeaders *headers;
    ServerFile *files; // Without their texts.
    size_t file_count;
    ProjectFile *found;
    size_t found_count;
    double began;
} Search;

static struct {
    Search *newest; // The one that is running, of those that weren't overtaken.
    Search *latest; // The one that somebody waits for.
    void (*found)(const ProjectFile *files, size_t count);
    char *folder; // The one that the headers are of.
    char *sought; // The one that they are being looked for in.
    Strings options;
    ProjectHeaders *headers;
    ServerFile *files;
    size_t file_count;
    bool outdated; // Files may have changed since the newest search began.
    bool planned;
    double rests; // Until then, so that files that keep changing don't keep it busy.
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

static void read_includes(Strings *includes, const char *text, size_t length) {
    for (size_t line = 0; line < length; line++) {
        const char *next = memchr(text + line, '\n', length - line);
        size_t end = next ? (size_t)(next - text) : length;
        size_t at = skip_spaces(text, end, line);
        Import import;

        if (at < end && text[at] == '#' && read_import(text + at + 1, end - at - 1, &import) && import.length > 0) {
            add(includes, part(import.name - 1, import.length + 1));
        }

        line = end;
    }
}

static char *option_for(const ProjectHeaders *headers, char quote, const char *folder, size_t length) {
    // clangd leaves out the uses of what is in a folder of the system, and -idirafter makes it one.
    const char *option = quote == '"' ? "-iquote" : project_hides_system(headers, folder, length) ? "-idirafter" : "-I";
    size_t size = strlen(option) + length + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s%.*s", option, (int)length, folder);

    return text;
}

static void find_folders(Search *search) {
    qsort(search->includes.items, search->includes.count, sizeof(char *), by_text);
    keep_different(&search->includes);

    for (size_t i = 0; i < search->includes.count; i++) {
        char quote = *search->includes.items[i];
        const char *include = search->includes.items[i] + 1;
        const char *name = name_of(include);
        const Strings *paths = &search->paths;

        for (size_t j = first_named(search->headers, name); j < paths->count; j++) {
            const char *path = paths->items[j];
            size_t length = included_from(path, include);

            if (strcmp(name_of(path), name) != 0) {
                break;
            }

            if (length > 0) {
                add(&search->options, option_for(search->headers, quote, path, length));
            }
        }
    }

    qsort(search->options.items, search->options.count, sizeof(char *), by_depth);
    keep_different(&search->options);
}

static void run(void *context) {
    Search *search = context;
    char error[ERROR_LIMIT];
    list_files(search);
    search->headers = project_headers_new(search->folder, search->deep, search->paths.items, search->paths.count);
    search->files = allocate(search->paths.count * sizeof *search->files);

    for (size_t i = 0; i < search->paths.count; i++) {
        const char *path = search->paths.items[i];
        LoadedFile file;

        if (platform_stamp(path).size > SIZE_LIMIT || !document_load(path, &file, error)) {
            continue;
        }

        search->files[search->file_count++] = (ServerFile){.path = duplicate(path), .stamp = file.stamp};
        project_headers_add(search->headers, path, file.stamp, file.bytes, file.length);
        read_includes(&search->includes, file.bytes, file.length);

        if (search->name && search->found_count < FOUND_LIMIT && has_word(file.bytes, file.length, search->name)) {
            search->found = reallocate(search->found, (search->found_count + 1) * sizeof *search->found);
            search->found[search->found_count++] = (ProjectFile){duplicate(path), file, NULL};
        } else {
            free(file.bytes);
        }
    }

    project_headers_finish(search->headers);

    for (size_t i = 0; i < search->file_count; i++) {
        search->files[i].language = project_headers_language(search->headers, search->files[i].path);
    }

    for (size_t i = 0; i < search->found_count; i++) {
        search->found[i].language = project_headers_language(search->headers, search->found[i].path);
    }

    find_folders(search);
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
    free_strings(&search->options);
    project_headers_free(search->headers);
    free(search->folder);
    free(search->name);
    free(search);
}

// Without a workspace it is the repository. A file in neither has only its own folder, as that can be the home folder.
static char *folder_of(const char *path, bool *deep) {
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
        char *folder = folder_of(app.left.path, &deep);

        if (strcmp(folder, project.folder) == 0) {
            server_use_headers(app.server, (const char *const *)project.options.items, project.options.count);

            // It takes a while and a lot of memory in a large project, so there every file waits until it matters.
            if (project.file_count <= AHEAD_LIMIT) {
                server_read_ahead(app.server, project.files, project.file_count);
            }
        }

        free(folder);
    }
}

// NULL if nothing that shows depends on what the project has.
static const char *dependent_path(void) {
    References *references = current_references();

    return references ? references_from(references) : app.left.written.project ? app.left.path : NULL;
}

static void look_again(void *unused) {
    (void)unused;
    project.planned = false;

    if (project.outdated) {
        headers_known();
    }
}

static void plan_search(void) {
    bool matters = dependent_path() || app.left.written.imports;

    if (matters && !project.planned && !project.newest) {
        project.planned = true;
        platform_after(fmax(REST_SECONDS, project.rests - platform_time()), look_again, NULL);
    }
}

// The language of a file can change without the file, and the server only looks at the files.
static bool changes_language(const Search *search) {
    size_t i = 0;

    for (size_t j = 0; i < project.file_count && j < search->file_count;) {
        const ServerFile *before = &project.files[i];
        const ServerFile *now = &search->files[j];
        int order = by_name(&before->path, &now->path);

        if (order == 0 && before->language != now->language) {
            return true;
        }

        i += order <= 0;
        j += order >= 0;
    }

    return false;
}

static void accept(Search *search) {
    // Other headers make the server read every file again, also if they are the same in the end.
    if (server_wants_headers(app.server) && changes_language(search)) {
        server_use_headers(app.server, NULL, 0);
    }

    headers_look_in(search->headers);
    project_headers_free(project.headers);
    project.headers = search->headers;
    search->headers = NULL;
    free(project.folder);
    project.folder = duplicate(search->folder);
    free_strings(&project.options);
    project.options = search->options;
    search->options = (Strings){0};
    free_files(project.files, project.file_count);
    project.files = search->files;
    project.file_count = search->file_count;
    search->files = NULL;
    search->file_count = 0;
    double now = platform_time();
    project.rests = now + REST_SHARE * (now - search->began);
    share_headers();

    if (dependent_path()) {
        headers_known();
    }

    if (project.outdated) {
        plan_search();
    }
}

static void done(void *context) {
    Search *search = context;

    // Swan may have stopped, or gone to another project.
    if (project.newest == search) {
        project.newest = NULL;
        accept(search);
    }

    if (project.latest == search) {
        project.latest = NULL;
        project.found(search->found, search->found_count);
    }

    free_search(search);
}

static Search *start(char *folder, bool deep, const char *name) {
    Search *search = allocate(sizeof *search);
    *search = (Search){.folder = folder, .deep = deep, .name = name ? duplicate(name) : NULL, .began = platform_time()};
    free(project.sought);
    project.sought = duplicate(folder);
    project.newest = search;
    project.outdated = false;
    platform_background(run, done, search);

    return search;
}

void project_changed(const char *folder) {
    const char *workspace = workspace_folder();

    // What begins with a dot isn't part of it, and Git changes its own folder often.
    if (folder && workspace && holds(workspace, folder) && strstr(folder + strlen(workspace), "/.")) {
        return;
    }

    project.outdated = true;
    plan_search();
}

void search_project(const char *name, void (*found)(const ProjectFile *files, size_t count)) {
    bool deep;
    char *folder = folder_of(app.left.path, &deep);
    project.found = found;
    project.latest = start(folder, deep, name);
}

void forget_project_search(void) {
    project.latest = NULL;
}

void share_project(void) {
    const char *dependent = dependent_path();
    const char *path = dependent ? dependent : app.left.path;

    if (!path || (!dependent && !server_wants_headers(app.server))) {
        return;
    }

    bool deep;
    char *folder = folder_of(path, &deep);
    bool sought = project.sought && strcmp(project.sought, folder) == 0;

    if (!sought || (dependent && project.outdated && !project.newest && platform_time() >= project.rests)) {
        start(folder, deep, NULL);
        return;
    }

    if (project.outdated) {
        plan_search();
    }

    free(folder);
    share_headers();
}

void stop_project(void) {
    headers_look_in(NULL);
    project_headers_free(project.headers);
    free(project.folder);
    free(project.sought);
    free_strings(&project.options);
    free_files(project.files, project.file_count);
    memset(&project, 0, sizeof project);
}
