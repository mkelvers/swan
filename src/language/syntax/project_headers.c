#include "project_headers.h"

#include "editor/text/allocate.h"
#include "frameworks.h"

#include <string.h>

enum { SIZE_LIMIT = 4 * 1024 * 1024, OTHER_LIMIT = 1000 };
#define NOWHERE SIZE_MAX

// A header needs Objective-C for itself if any of it is in it. What it is to others is whether they fail in C.
typedef enum { RULE_ANY, RULE_FAILS, RULE_COUNT } Rule;

typedef struct {
    char *path;
    FileStamp stamp;
    bool read;
    bool waiting;
    bool objc[RULE_COUNT];
} Header;

// The first one is Objective-C if the second one is.
typedef struct {
    size_t from;
    size_t to;
    Rule from_rule;
    Rule to_rule;
} Link;

struct ProjectHeaders {
    char *folder;
    bool deep;
    char **paths; // In the order of their names.
    const char **names; // The last part of each path.
    size_t listed;
    const char **system; // Those with the name of a header of the system.
    size_t system_count;
    Header *headers; // One for each path, and then others that they import, such as from a hidden folder.
    size_t count;
    size_t capacity;
    Link *links; // Only until it is finished, as is what waits to be read.
    size_t link_count;
    size_t link_capacity;
    size_t *waiting;
    size_t waiting_count;
    size_t waiting_capacity;
};

static const char *last_part(const char *path) {
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

size_t first_named(const ProjectHeaders *project, const char *name) {
    size_t low = 0;
    size_t high = project->listed;

    while (low < high) {
        size_t middle = (low + high) / 2;

        if (strcmp(project->names[middle], name) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

size_t included_from(const char *path, const char *include) {
    size_t length = strlen(path);
    size_t size = strlen(include);
    bool ends = length > size + 1 && path[length - size - 1] == '/' && strcmp(path + length - size, include) == 0;

    return ends ? length - size - 1 : 0;
}

static void find_system_names(ProjectHeaders *project) {
    static const char *const names[] = {"assert.h", "complex.h", "ctype.h", "errno.h",  "fcntl.h",  "float.h",
                                        "limits.h", "locale.h",  "math.h",  "setjmp.h", "signal.h", "stdarg.h",
                                        "stdbool.h", "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "string.h",
                                        "threads.h", "time.h",   "unistd.h", "wchar.h", "wctype.h"};

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        size_t j = first_named(project, names[i]);

        for (; j < project->listed && strcmp(project->names[j], names[i]) == 0; j++) {
            project->system = reallocate(project->system, (project->system_count + 1) * sizeof *project->system);
            project->system[project->system_count++] = project->paths[j];
        }
    }
}

bool project_hides_system(const ProjectHeaders *project, const char *folder, size_t length) {
    for (size_t i = 0; i < project->system_count; i++) {
        const char *path = project->system[i];

        if ((size_t)(last_part(path) - path) == length + 1 && memcmp(path, folder, length) == 0) {
            return true;
        }
    }

    return false;
}

ProjectHeaders *project_headers_new(const char *folder, bool deep, char *const *paths, size_t count) {
    ProjectHeaders *project = allocate(sizeof *project);
    *project = (ProjectHeaders){.folder = duplicate(folder), .deep = deep, .listed = count, .count = count,
                                .capacity = count, .paths = allocate(count * sizeof *project->paths),
                                .names = allocate(count * sizeof *project->names),
                                .headers = allocate(count * sizeof *project->headers)};

    for (size_t i = 0; i < count; i++) {
        project->paths[i] = duplicate(paths[i]);
        project->names[i] = last_part(project->paths[i]);
        project->headers[i] = (Header){.path = project->paths[i]};
    }

    find_system_names(project);

    return project;
}

void project_headers_free(ProjectHeaders *project) {
    if (!project) {
        return;
    }

    for (size_t i = 0; i < project->count; i++) {
        free(project->headers[i].path);
    }

    free(project->headers);
    free(project->paths);
    free(project->names);
    free(project->system);
    free(project->links);
    free(project->waiting);
    free(project->folder);
    free(project);
}

bool project_headers_cover(const ProjectHeaders *project, const char *path) {
    size_t length = strlen(project->folder);
    length -= length > 0 && project->folder[length - 1] == '/';

    return strncmp(path, project->folder, length) == 0 && path[length] == '/' &&
           (project->deep || !strchr(path + length + 1, '/'));
}

static size_t header_at(const ProjectHeaders *project, const char *path) {
    const char *name = last_part(path);

    for (size_t i = first_named(project, name); i < project->listed; i++) {
        if (strcmp(project->paths[i], path) == 0) {
            return i;
        }

        if (strcmp(project->names[i], name) != 0) {
            break;
        }
    }

    for (size_t i = project->listed; i < project->count; i++) {
        if (strcmp(project->headers[i].path, path) == 0) {
            return i;
        }
    }

    return NOWHERE;
}

static size_t depth_of(const char *path, size_t length) {
    size_t depth = 0;

    for (size_t i = 0; i < length; i++) {
        depth += path[i] == '/';
    }

    return depth;
}

// The one whose folder clang gets first, as project.c orders them.
static size_t header_ending_in(const ProjectHeaders *project, const char *include, bool angled) {
    size_t best = NOWHERE;
    size_t best_length = 0;
    const char *name = last_part(include);

    for (size_t i = first_named(project, name); i < project->listed; i++) {
        const char *path = project->paths[i];

        if (strcmp(project->names[i], name) != 0) {
            break;
        }

        size_t length = included_from(path, include);

        if (length == 0) {
            continue;
        }

        if (best != NOWHERE) {
            const char *other = project->paths[best];
            bool last = angled && project_hides_system(project, path, length);
            bool other_last = angled && project_hides_system(project, other, best_length);
            size_t depth = depth_of(path, length);
            size_t other_depth = depth_of(other, best_length);
            int order = memcmp(path, other, length < best_length ? length : best_length);
            bool earlier = order < 0 || (order == 0 && length < best_length);

            if (last != other_last ? last : depth != other_depth ? depth > other_depth : !earlier) {
                continue;
            }
        }

        best = i;
        best_length = length;
    }

    return best;
}

static size_t header_named(const ProjectHeaders *project, Import import) {
    static const char middle[] = ".framework/Headers";
    char *name = allocate(import.length + sizeof middle);
    snprintf(name, import.length + 1, "%.*s", (int)import.length, import.name);
    size_t found = header_ending_in(project, name, import.quote == '<');
    char *slash = strchr(name, '/');

    if (found == NOWHERE && import.quote == '<' && slash) {
        size_t framework = (size_t)(slash - name);
        snprintf(name, import.length + sizeof middle, "%.*s%s%.*s", (int)framework, import.name, middle,
                 (int)(import.length - framework), import.name + framework);
        found = header_ending_in(project, name, true);
    }

    free(name);

    return found;
}

static bool in_library(Import import) {
    return import.quote == '<' && memchr(import.name, '/', import.length);
}

static void link_to(ProjectHeaders *project, size_t from, Rule from_rule, size_t to, Rule to_rule) {
    if (project->link_count == project->link_capacity) {
        project->link_capacity = 2 * project->link_capacity + 256;
        project->links = reallocate(project->links, project->link_capacity * sizeof *project->links);
    }

    project->links[project->link_count++] = (Link){from, to, from_rule, to_rule};
    Header *header = &project->headers[to];

    if (header->read || header->waiting) {
        return;
    }

    if (project->waiting_count == project->waiting_capacity) {
        project->waiting_capacity = 2 * project->waiting_capacity + 64;
        project->waiting = reallocate(project->waiting, project->waiting_capacity * sizeof *project->waiting);
    }

    header->waiting = true;
    project->waiting[project->waiting_count++] = to;
}

static size_t header_beside(ProjectHeaders *project, const char *path, Import import) {
    char *beside = path_beside(path, import.name, import.length);
    size_t found = header_at(project, beside);
    bool other = found == NOWHERE && project->count - project->listed < OTHER_LIMIT && platform_stamp(beside).file != 0;

    if (!other) {
        free(beside);
        return found;
    }

    if (project->count == project->capacity) {
        project->capacity = 2 * project->capacity + 16;
        project->headers = reallocate(project->headers, project->capacity * sizeof *project->headers);
    }

    project->headers[project->count] = (Header){.path = beside};

    return project->count++;
}

static bool framework_fails(Import import) {
    if (framework_known(import.name, import.length) == FRAMEWORK_UNREAD) {
        char *name = memcpy(allocate(import.length + 1), import.name, import.length);
        name[import.length] = 0;
        framework_read(name);
        free(name);
    }

    return framework_known(import.name, import.length) == FRAMEWORK_OBJC;
}

static void follow(ProjectHeaders *project, size_t from, Rule rule, const Imports *imports) {
    for (size_t i = 0; i < imports->count && !project->headers[from].objc[rule]; i++) {
        Import import = imports->items[i];
        bool library = in_library(import);
        size_t to = import.quote == '"' ? header_beside(project, project->headers[from].path, import) : NOWHERE;
        to = to == NOWHERE ? header_named(project, import) : to;

        if (to != NOWHERE) {
            link_to(project, from, rule, to, library ? RULE_FAILS : rule);
        } else if (library) {
            project->headers[from].objc[rule] = framework_fails(import);
        }
    }
}

static void read_text(ProjectHeaders *project, size_t index, FileStamp stamp, const char *text, size_t length) {
    Imports imports = {0};
    Header *header = &project->headers[index];
    header->read = true;
    header->stamp = stamp;
    header->objc[RULE_ANY] = has_objc(text, length, &imports);
    follow(project, index, RULE_ANY, &imports);
    imports.count = 0;
    project->headers[index].objc[RULE_FAILS] = fails_in_c(text, length, &imports);
    follow(project, index, RULE_FAILS, &imports);
    free(imports.items);
}

void project_headers_add(ProjectHeaders *project, const char *path, FileStamp stamp, const char *text, size_t length) {
    size_t index = language_with_objc(path) ? header_at(project, path) : NOWHERE;

    if (index != NOWHERE && !project->headers[index].read) {
        read_text(project, index, stamp, text, length);
    }
}

static void read_waiting(ProjectHeaders *project) {
    while (project->waiting_count > 0) {
        size_t index = project->waiting[--project->waiting_count];
        const char *path = project->headers[index].path;
        char *text;
        size_t length;
        FileStamp stamp;
        char error[ERROR_LIMIT];

        if (!project->headers[index].read && platform_stamp(path).size <= SIZE_LIMIT &&
            platform_read(path, &text, &length, &stamp, error)) {
            read_text(project, index, stamp, text, length);
            free(text);
        }
    }
}

void project_headers_finish(ProjectHeaders *project) {
    read_waiting(project);

    // Headers can import each other in a circle, so it goes on until nothing changes.
    for (bool changed = true; changed;) {
        changed = false;

        for (size_t i = project->link_count; i-- > 0;) {
            Link link = project->links[i];
            bool *objc = &project->headers[link.from].objc[link.from_rule];

            if (!*objc && project->headers[link.to].objc[link.to_rule]) {
                *objc = true;
                changed = true;
            }
        }
    }

    free(project->links);
    free(project->waiting);
    project->links = NULL;
    project->waiting = NULL;
}

static HeaderAnswer answer(const ProjectHeaders *project, size_t index, Rule rule) {
    if (index == NOWHERE || !project->headers[index].read) {
        return HEADER_UNKNOWN;
    }

    return project->headers[index].objc[rule] ? HEADER_OBJC : HEADER_C;
}

Language *project_headers_language(const ProjectHeaders *project, const char *path) {
    Language *objc = language_with_objc(path);

    return objc && answer(project, header_at(project, path), RULE_ANY) == HEADER_OBJC ? objc : language_for(path);
}

HeaderAnswer project_header_at(const ProjectHeaders *project, const char *path, FileStamp stamp) {
    size_t index = header_at(project, path);
    FileStamp known = index == NOWHERE ? (FileStamp){0} : project->headers[index].stamp;
    bool same = known.file == stamp.file && known.size == stamp.size && known.modified == stamp.modified;

    return same ? answer(project, index, RULE_ANY) : HEADER_UNKNOWN;
}

HeaderAnswer project_header_named(const ProjectHeaders *project, Import import) {
    return answer(project, header_named(project, import), in_library(import) ? RULE_FAILS : RULE_ANY);
}
