#include "references.h"

#include "connection.h"
#include "editor/text/allocate.h"
#include "paths.h"
#include "platform/platform.h"
#include "problems.h"
#include "protocol.h"
#include "reading.h"
#include "search.h"

#include <string.h>

// The protocol doesn't say which places declare the name. Asking with and without them tells.
enum { WITH_DECLARATIONS, WITHOUT_DECLARATIONS };

typedef struct {
    FileStamp stamp;
    bool missing;
} FileNow;

struct PlacesJob {
    Server *server; // NULL once nobody waits for them.
    yyjson_doc *answers[2];
    char *asked_from;
    bool reads_files;
    ReferenceList list;
    FileNow *files;
};

void free_references(ReferenceList *list) {
    for (size_t i = 0; i < list->path_count; i++) {
        free(list->paths[i]);
    }

    free(list->paths);
    free(list->places);
    *list = (ReferenceList){0};
}

void forget_references(Server *server) {
    ReferenceQuestion *question = &server->references;
    end_search(server);
    question->private_request = 0;

    for (int i = 0; i < 2; i++) {
        question->requests[i] = 0;
        yyjson_doc_free(question->answers[i]);
        question->answers[i] = NULL;
    }

    if (question->job) {
        question->job->server = NULL;
        question->job = NULL;
    }
}

static int compare(const void *left, const void *right) {
    const Reference *a = left;
    const Reference *b = right;
    int path = a->path == b->path ? 0 : strcmp(a->path, b->path);

    if (path != 0) {
        return path;
    }

    if (a->start.line != b->start.line) {
        return a->start.line < b->start.line ? -1 : 1;
    }

    if (a->start.unit != b->start.unit) {
        return a->start.unit < b->start.unit ? -1 : 1;
    }

    return a->declaration - b->declaration;
}

static bool same_place(const Reference *a, const Reference *b) {
    return a->path == b->path && a->start.line == b->start.line && a->start.unit == b->start.unit;
}

static void add_path(ReferenceList *list, char *path) {
    list->paths = reallocate(list->paths, (list->path_count + 1) * sizeof *list->paths);
    list->paths[list->path_count++] = path;
}

static void read_places(yyjson_doc *answer, bool declaration, ReferenceList *list) {
    yyjson_val *result = yyjson_obj_get(yyjson_doc_get_root(answer), "result");
    yyjson_arr_iter items = yyjson_arr_iter_with(result);
    list->places = reallocate(list->places, (list->count + yyjson_arr_size(result)) * sizeof *list->places);
    const char *last = "";
    char *path = NULL;

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        yyjson_val *range = yyjson_obj_get(item, "range");
        const char *uri = yyjson_get_str(yyjson_obj_get(item, "uri"));

        if (uri && strcmp(uri, last) != 0) {
            last = uri;
            path = path_in(uri);

            if (path) {
                add_path(list, path);
            }
        }

        if (uri && path) {
            list->places[list->count++] = (Reference){path, position_in(yyjson_obj_get(range, "start")),
                                                      position_in(yyjson_obj_get(range, "end")), declaration};
        }
    }
}

static ReferenceList put_in_order(ReferenceList said) {
    ReferenceList list = {.places = said.places};
    qsort(said.places, said.count, sizeof *said.places, compare);

    for (size_t i = 0; i < said.count; i++) {
        Reference place = said.places[i];

        if (list.path_count == 0 || strcmp(list.paths[list.path_count - 1], place.path) != 0) {
            add_path(&list, duplicate(place.path));
        }

        place.path = list.paths[list.path_count - 1];

        // A use that also comes as a declaration is none, and comes first.
        if (list.count == 0 || !same_place(&list.places[list.count - 1], &place)) {
            list.places[list.count++] = place;
        }
    }

    said.places = NULL;
    free_references(&said);

    return list;
}

static bool names(const ReferenceList *list, const char *path) {
    for (size_t i = 0; i < list->path_count; i++) {
        if (strcmp(list->paths[i], path) == 0) {
            return true;
        }
    }

    return false;
}

// clangd's index knows a file that was opened through a link by its other name too, and with the text on the disk.
static void leave_out_other_name(ReferenceList *list, const char *path) {
    char *real = without_folder_links(path);
    size_t kept = 0;

    if (real && strcmp(real, path) != 0 && names(list, path)) {
        for (size_t i = 0; i < list->count; i++) {
            if (strcmp(list->places[i].path, real) != 0) {
                list->places[kept++] = list->places[i];
            }
        }

        list->count = kept;
    }

    free(real);
}

static void find_places(void *context) {
    PlacesJob *job = context;
    ReferenceList said = {0};

    for (int i = 0; i < 2; i++) {
        read_places(job->answers[i], i == WITH_DECLARATIONS, &said);
        yyjson_doc_free(job->answers[i]);
    }

    job->list = put_in_order(said);
    leave_out_other_name(&job->list, job->asked_from);
    job->files = allocate(job->list.path_count * sizeof *job->files);

    for (size_t i = 0; i < job->list.path_count && job->reads_files; i++) {
        FileStamp stamp = platform_stamp(job->list.paths[i]);
        job->files[i] = (FileNow){stamp, !has_stamp(stamp) && platform_is_missing(job->list.paths[i])};
    }
}

static int ask(Server *server, const Document *about, size_t offset, bool declarations) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(about, "textDocument/references", &parameters, &document);
    add_position(message, parameters, "position", about->text, offset);
    yyjson_mut_val *context = yyjson_mut_obj_add_obj(message, parameters, "context");
    yyjson_mut_obj_add_bool(message, context, "includeDeclaration", declarations);

    return send_request(server, message);
}

// Only clangd answers this. The name that it gives to what is private to a file begins with the name of the file.
static int ask_private(Server *server, const Document *about, size_t offset) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(about, "textDocument/symbolInfo", &parameters, &document);
    add_position(message, parameters, "position", about->text, offset);

    return send_request(server, message);
}

static bool is_private(const char *path, yyjson_val *result) {
    const char *file = strrchr(path, '/') + 1;
    size_t length = strlen(file);
    bool header = length > 2 && strcmp(file + length - 2, ".h") == 0;
    yyjson_arr_iter symbols = yyjson_arr_iter_with(result);
    size_t count = 0;

    for (yyjson_val *symbol; !header && (symbol = yyjson_arr_iter_next(&symbols)); count++) {
        const char *name = yyjson_get_str(yyjson_obj_get(symbol, "usr"));

        if (!name || strncmp(name, "c:", 2) != 0 || strncmp(name + 2, file, length) != 0 || name[length + 2] != '@') {
            return false;
        }
    }

    return count > 0;
}

void ask_references(Server *server, const Document *about) {
    ReferenceQuestion *question = &server->references;
    question->requests[WITH_DECLARATIONS] = ask(server, about, question->offset, true);
    question->requests[WITHOUT_DECLARATIONS] = ask(server, about, question->offset, false);
}

bool waits_for_references(const Server *server) {
    const ReferenceQuestion *question = &server->references;

    return question->requests[WITH_DECLARATIONS] || question->requests[WITHOUT_DECLARATIONS] || question->job;
}

static bool is_open(Server *server, const char *path) {
    const char *about = server->search.about.path;

    return find_document(server, path) || (about && strcmp(about, path) == 0);
}

static int by_text(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// Nothing waits to be read at the end of a search, so a file without a stamp is then one that the search didn't find the
// name in.
static bool read_if_old(Server *server, const char *path, FileStamp now, bool at_end) {
    const ReadFile *read = find_read(server, path);

    if (!read || !has_stamp(now) || same_stamps(read->stamp, now)) {
        return false;
    }

    if (!has_stamp(read->stamp) && (!at_end || is_open(server, path))) {
        return false;
    }

    if (at_end || !read->outdated) {
        read_changed(server, path, now);
    }

    return true;
}

static bool has_text_of(const Server *server, const char *path) {
    bool has = find_read(server, path);

    for (size_t i = 0; i < server->linked_count && !has; i++) {
        has = strcmp(server->linked[i].real, path) == 0;
    }

    return has;
}

static void leave_out_gone(Server *server, ReferenceList *list, const FileNow *files) {
    bool at_end = server->search.going && server->search.complete;
    bool any = false;
    size_t kept = 0;

    for (size_t i = 0; i < server->linked_count && at_end; i++) {
        const LinkedFile *linked = &server->linked[i];
        char **path = bsearch(&linked->real, list->paths, list->path_count, sizeof *list->paths, by_text);

        if (path) {
            read_if_old(server, linked->path, files[path - list->paths].stamp, at_end);
        }
    }

    for (size_t i = 0; i < list->path_count; i++) {
        char *path = list->paths[i];
        bool old = read_if_old(server, path, files[i].stamp, at_end);
        bool gone = files[i].missing && has_text_of(server, path) && !is_open(server, path);

        if (old || gone) {
            *path = 0;
            any = true;
        }
    }

    for (size_t i = 0; i < list->count && any; i++) {
        if (*list->places[i].path) {
            list->places[kept++] = list->places[i];
        }
    }

    list->count = any ? kept : list->count;
}

static void places_found(void *context) {
    PlacesJob *job = context;
    Server *server = job->server;

    if (server) {
        server->references.job = NULL;
        bool at_end = server->search.going && server->search.complete;

        if (job->reads_files) {
            leave_out_gone(server, &job->list, job->files);
        }

        if (at_end && !server->search.complete) {
            free_references(&job->list);
            continue_search(server);
        } else if (server->search.going) {
            answer_search(server, job->list);
        } else {
            server->references.answered(job->list, server->references.private);
        }
    } else {
        free_references(&job->list);
    }

    free(job->files);
    free(job->asked_from);
    free(job);
}

bool read_references(Server *server, int request, yyjson_doc *message) {
    ReferenceQuestion *question = &server->references;

    // It was asked first, so its answer comes before the others.
    if (request == question->private_request) {
        question->private_request = 0;
        question->private = is_private(server->edited.path, yyjson_obj_get(yyjson_doc_get_root(message), "result"));
        return false;
    }

    int which = request == question->requests[WITH_DECLARATIONS] ? WITH_DECLARATIONS : WITHOUT_DECLARATIONS;

    if (request != question->requests[which]) {
        return false;
    }

    question->requests[which] = 0;
    question->answers[which] = message;

    if (!waits_for_references(server)) {
        question->job = allocate(sizeof *question->job);
        *question->job = (PlacesJob){
            .server = server,
            .asked_from = duplicate(asked_about(server)->path),
            .reads_files = server->read_count > 0,
        };
        memcpy(question->job->answers, question->answers, sizeof question->answers);
        memset(question->answers, 0, sizeof question->answers);
        platform_background(find_places, places_found, question->job);
    }

    return true;
}

bool begin_references(Server *server, const char *path, size_t offset) {
    if (!find_document(server, path) || !server->ready || !server->finds_references) {
        return false;
    }

    forget_references(server);
    server->references.offset = offset;
    server->references.private = false;

    return true;
}

bool server_find_references(Server *server, const char *path, size_t offset, ReferenceAnswer answered) {
    if (!begin_references(server, path, offset)) {
        return false;
    }

    server->references.answered = answered;

    if (server_wants_headers(server)) {
        server->references.private_request = ask_private(server, &server->edited, offset);
    }

    ask_references(server, &server->edited);

    return true;
}
