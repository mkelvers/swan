#include "references.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "platform/platform.h"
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

void forget_read(Server *server, const char *path) {
    size_t kept = 0;

    for (size_t i = 0; i < server->read_count; i++) {
        if (path && strcmp(server->read[i].path, path) != 0) {
            server->read[kept++] = server->read[i];
        } else {
            free(server->read[i].path);
        }
    }

    server->read_count = kept;

    if (kept == 0) {
        free(server->read);
        server->read = NULL;
    }
}

void read_again(Server *server) {
    for (size_t i = 0; i < server->read_count; i++) {
        server->read[i].stamp = (FileStamp){-1, -1, -1};
    }
}

static const ReadFile *find_read(const Server *server, const char *path) {
    for (size_t i = 0; i < server->read_count; i++) {
        if (strcmp(server->read[i].path, path) == 0) {
            return &server->read[i];
        }
    }

    return NULL;
}

static bool same(FileStamp a, FileStamp b) {
    return a.file == b.file && a.size == b.size && a.modified == b.modified;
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
    free(question->stamps);
    question->stamps = NULL;
    question->files = NULL;
    question->file_count = 0;
    question->unread = 0;
}

void forget_references(Server *server) {
    close_files(server);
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

            server->read = reallocate(server->read, (server->read_count + 1) * sizeof *server->read);
            server->read[server->read_count++] = (ReadFile){duplicate(path), question->stamps[i]};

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

    if (question->requests[WITH_DECLARATIONS] || question->requests[WITHOUT_DECLARATIONS]) {
        return;
    }

    ReferenceList list = combine(question->found[WITH_DECLARATIONS], question->found[WITHOUT_DECLARATIONS]);
    memset(question->found, 0, sizeof question->found);
    close_files(server);
    question->answered(list.places, list.count, question->private);
    free_places(&list);
}

// Takes the text.
static void open_file(Server *server, const char *path, char *text, size_t length, FileStamp stamp) {
    ReferenceQuestion *question = &server->references;
    forget_read(server, path);
    question->files = reallocate(question->files, (question->file_count + 1) * sizeof *question->files);
    question->stamps = reallocate(question->stamps, (question->file_count + 1) * sizeof *question->stamps);
    question->stamps[question->file_count] = stamp;
    Document *file = &question->files[question->file_count++];
    *file = (Document){.language = server->edited.language, .path = duplicate(path), .uri = uri_for(path),
                       .text = buffer_new(text, length), .version = 1};
    send_opened(server, file);
}

// The name may be gone from a file since the server has read it, and so may the file.
static void open_changed(Server *server) {
    size_t i = 0;

    while (i < server->read_count) {
        FileStamp stamp = platform_stamp(server->read[i].path);
        char error[ERROR_LIMIT];
        char *text;
        size_t length;

        if (same(stamp, server->read[i].stamp)) {
            i++;
            continue;
        }

        char *path = duplicate(server->read[i].path);

        if (!platform_read(path, &text, &length, &stamp, error)) {
            text = NULL;
            length = 0;
        }

        // This takes it from the list.
        open_file(server, path, text, length, stamp);
        free(path);
    }
}

static bool begin_question(Server *server, const char *path, size_t offset, ReferenceAnswer answered) {
    if (!find_document(server, path) || !server->ready || !server->finds_references) {
        return false;
    }

    forget_references(server);
    server->references.answered = answered;
    server->references.offset = offset;
    server->references.private = false;

    return true;
}

bool server_search_references(Server *server, const char *path, size_t offset, const ServerFile *files, size_t count,
                              ReferenceAnswer answered) {
    if (!begin_question(server, path, offset, answered)) {
        return false;
    }

    for (size_t i = 0; i < count; i++) {
        const ReadFile *read = find_read(server, files[i].path);

        if (strcmp(files[i].path, path) != 0 && !(read && same(read->stamp, files[i].stamp))) {
            char *text = memcpy(allocate(files[i].length), files[i].text, files[i].length);
            open_file(server, files[i].path, text, files[i].length, files[i].stamp);
        }
    }

    open_changed(server);
    server->references.unread = server->references.file_count;

    if (server->references.unread == 0) {
        ask_both(server);
    }

    return true;
}

bool server_find_references(Server *server, const char *path, size_t offset, ReferenceAnswer answered) {
    if (!begin_question(server, path, offset, answered)) {
        return false;
    }

    if (server_wants_headers(server)) {
        server->references.private_request = ask_private(server, &server->edited, offset);
    }

    ask_both(server);

    return true;
}
