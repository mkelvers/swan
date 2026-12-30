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

static void free_places(ReferenceList *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->places[i].path);
    }

    free(list->places);
    *list = (ReferenceList){0};
}

void forget_references(Server *server) {
    end_search(server);
    server->references.private_request = 0;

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
    return server->references.requests[WITH_DECLARATIONS] || server->references.requests[WITHOUT_DECLARATIONS];
}

// A search reads a file again that has changed since the server read it. For other questions, the name can be gone, and
// maybe the file too.
static void leave_out_gone(Server *server, ReferenceList *list) {
    size_t kept = 0;

    for (size_t i = 0, end; i < list->count; i = end) {
        const char *path = list->places[i].path;
        const ReadFile *read = find_read(server, path);
        FileStamp now = read && has_stamp(read->stamp) ? platform_stamp(path) : (FileStamp){0};
        bool gone = read && has_stamp(read->stamp) && !same_stamps(now, read->stamp);

        if (gone) {
            read_changed(server, path, now);
        }

        for (end = i + 1; end < list->count && strcmp(list->places[end].path, path) == 0;) {
            end++;
        }

        for (size_t j = i; j < end; j++) {
            if (gone) {
                free(list->places[j].path);
            } else {
                list->places[kept++] = list->places[j];
            }
        }
    }

    list->count = kept;
}

void read_references(Server *server, int request, yyjson_val *result) {
    ReferenceQuestion *question = &server->references;

    // It was asked first, so its answer comes before the others.
    if (request == question->private_request) {
        question->private_request = 0;
        question->private = is_private(server->edited.path, result);
        return;
    }

    int which = request == question->requests[WITH_DECLARATIONS] ? WITH_DECLARATIONS : WITHOUT_DECLARATIONS;

    if (request != question->requests[which]) {
        return;
    }

    question->requests[which] = 0;
    question->found[which] = read_places(result);

    if (waits_for_references(server)) {
        return;
    }

    ReferenceList list = combine(question->found[WITH_DECLARATIONS], question->found[WITHOUT_DECLARATIONS]);
    memset(question->found, 0, sizeof question->found);
    leave_out_gone(server, &list);

    if (server->search.going) {
        answer_search(server, list.places, list.count);
    } else {
        question->answered(list.places, list.count, question->private);
    }

    free_places(&list);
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
