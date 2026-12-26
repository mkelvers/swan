#include "references.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"

#include <string.h>

// The protocol doesn't say which places declare the name. Asking with and without them tells.
enum { WITH_DECLARATIONS, WITHOUT_DECLARATIONS };

static void free_places(ReferenceList *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->places[i].path);
    }

    free(list->places);
    *list = (ReferenceList){0};
}

static void close_files(Server *server) {
    ReferenceQuestion *question = &server->references;

    for (size_t i = 0; i < question->file_count; i++) {
        Document *file = &question->files[i];

        if (server->process) {
            send_about_document(server, file, "textDocument/didClose");
        }

        free(file->path);
        free(file->uri);
        buffer_free(file->text);
    }

    free(question->files);
    question->files = NULL;
    question->file_count = 0;
    question->unread = 0;
}

void forget_references(Server *server) {
    close_files(server);

    for (int i = 0; i < 2; i++) {
        server->references.requests[i] = 0;
        free_places(&server->references.found[i]);
    }
}

static int compare(const void *left, const void *right) {
    const Reference *a = left;
    const Reference *b = right;
    int path = strcmp(a->path, b->path);

    if (path != 0) {
        return path;
    }

    if (a->start.line != b->start.line) {
        return a->start.line < b->start.line ? -1 : 1;
    }

    return a->start.unit < b->start.unit ? -1 : a->start.unit > b->start.unit;
}

static ReferenceList read_places(yyjson_val *result) {
    ReferenceList list = {.places = allocate(yyjson_arr_size(result) * sizeof(Reference))};
    yyjson_arr_iter items = yyjson_arr_iter_with(result);

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        yyjson_val *range = yyjson_obj_get(item, "range");
        char *path = path_in(yyjson_get_str(yyjson_obj_get(item, "uri")));

        if (path) {
            list.places[list.count++] = (Reference){path, position_in(yyjson_obj_get(range, "start")),
                                                    position_in(yyjson_obj_get(range, "end")), false};
        }
    }

    qsort(list.places, list.count, sizeof *list.places, compare);

    return list;
}

// Takes the places of both lists.
static ReferenceList combine(ReferenceList all, ReferenceList uses) {
    size_t use_count = uses.count;
    ReferenceList list = {reallocate(uses.places, (uses.count + all.count) * sizeof(Reference)), uses.count};

    for (size_t i = 0; i < all.count; i++) {
        Reference place = all.places[i];

        if (bsearch(&place, list.places, use_count, sizeof place, compare)) {
            free(place.path);
        } else {
            place.declaration = true;
            list.places[list.count++] = place;
        }
    }

    free(all.places);
    qsort(list.places, list.count, sizeof *list.places, compare);

    return list;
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

static void ask_both(Server *server) {
    ReferenceQuestion *question = &server->references;
    question->requests[WITH_DECLARATIONS] = ask(server, &server->edited, question->offset, true);
    question->requests[WITHOUT_DECLARATIONS] = ask(server, &server->edited, question->offset, false);
}

// Every file counts once, though a server can tell about it more often.
void file_was_read(Server *server, const char *path) {
    ReferenceQuestion *question = &server->references;

    for (size_t i = 0; path && question->unread > 0 && i < question->file_count; i++) {
        Document *file = &question->files[i];

        if (file->version > 0 && strcmp(file->path, path) == 0) {
            file->version = 0;

            if (--question->unread == 0) {
                ask_both(server);
            }
        }
    }
}

void server_stop_reading(Server *server) {
    if (server && server->references.unread > 0) {
        server->references.unread = 0;
        ask_both(server);
    }
}

void read_references(Server *server, int request, yyjson_val *result) {
    ReferenceQuestion *question = &server->references;

    int which = request == question->requests[WITH_DECLARATIONS] ? WITH_DECLARATIONS : WITHOUT_DECLARATIONS;

    if (request != question->requests[which]) {
        return;
    }

    question->requests[which] = 0;
    question->found[which] = read_places(result);

    if (question->requests[WITH_DECLARATIONS] || question->requests[WITHOUT_DECLARATIONS]) {
        return;
    }

    ReferenceList list = combine(question->found[WITH_DECLARATIONS], question->found[WITHOUT_DECLARATIONS]);
    memset(question->found, 0, sizeof question->found);
    close_files(server);
    question->answered(list.places, list.count);
    free_places(&list);
}

bool server_search_references(Server *server, const char *path, size_t offset, const ServerFile *files, size_t count,
                              ReferenceAnswer answered) {
    const Document *edited = find_document(server, path);

    if (!edited || !server->ready || !server->finds_references) {
        return false;
    }

    forget_references(server);
    ReferenceQuestion *question = &server->references;
    question->answered = answered;
    question->offset = offset;
    question->files = allocate(count * sizeof *question->files);

    for (size_t i = 0; i < count; i++) {
        if (strcmp(files[i].path, path) == 0) {
            continue;
        }

        char *text = memcpy(allocate(files[i].length), files[i].text, files[i].length);
        Document *file = &question->files[question->file_count++];
        *file = (Document){.language = edited->language, .path = duplicate(files[i].path),
                           .uri = uri_for(files[i].path), .text = buffer_new(text, files[i].length), .version = 1};
        send_opened(server, file);
    }

    question->unread = question->file_count;

    if (question->unread == 0) {
        ask_both(server);
    }

    return true;
}

bool server_find_references(Server *server, const char *path, size_t offset, ReferenceAnswer answered) {
    return server_search_references(server, path, offset, NULL, 0, answered);
}
