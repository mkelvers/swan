#include "server.h"

#include "messages.h"
#include "platform.h"
#include "positions.h"
#include "syntax/languages.h"
#include "text/allocate.h"

#include <string.h>
#include <yyjson.h>

enum { TEXT_LIMIT = 16 * 1024 * 1024, ARGUMENT_LIMIT = 32, START_LIMIT = 3 };

typedef enum {
    SYNC_NONE,
    SYNC_FULL,
    SYNC_CHANGES,
} Sync;

struct Server {
    const Language *language;
    char *root;
    char *path;
    char *uri;
    Buffer *text;
    int version;

    PlatformProcess *process; // NULL if it couldn't start or gave up.
    int starts;
    Inbox inbox;
    bool ready;
    Sync sync;
    bool wants_saves;
    int last_request;
    int initialize_request;

    Problem *problems;
    size_t problem_count;
};

static char *copy_text(const char *text) {
    size_t size = strlen(text) + 1;

    return memcpy(allocate(size), text, size);
}

static char *uri_for(const char *path) {
    static const char hex[] = "0123456789ABCDEF";
    char *uri = allocate(strlen(path) * 3 + sizeof "file://");
    size_t length = sizeof "file://" - 1;
    memcpy(uri, "file://", length);

    for (const char *byte = path; *byte; byte++) {
        bool plain = (*byte >= 'a' && *byte <= 'z') || (*byte >= 'A' && *byte <= 'Z') ||
                     (*byte >= '0' && *byte <= '9') || strchr("/-._~", *byte);

        if (plain) {
            uri[length++] = *byte;
        } else {
            uri[length++] = '%';
            uri[length++] = hex[(unsigned char)*byte >> 4];
            uri[length++] = hex[(unsigned char)*byte & 0xF];
        }
    }

    uri[length] = 0;

    return uri;
}

static int hex_value(char digit) {
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }

    digit = (char)(digit | 0x20);

    return digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 : -1;
}

// Servers don't all escape the same characters, so only the paths can be compared.
static char *path_in(const char *uri) {
    if (!uri || strncmp(uri, "file://", 7) != 0) {
        return NULL;
    }

    char *path = copy_text(uri + 7);
    size_t length = 0;

    for (const char *byte = path; *byte; byte++) {
        int high = *byte == '%' ? hex_value(byte[1]) : -1;
        int low = high >= 0 ? hex_value(byte[2]) : -1;
        path[length++] = low >= 0 ? (char)(high << 4 | low) : *byte;
        byte += low >= 0 ? 2 : 0;
    }

    path[length] = 0;

    return path;
}

static bool holds_root(const Language *language, const char *folder) {
    const char *name;

    for (int i = 0; (name = language_setting(language, "roots", i)); i++) {
        char *path = path_join(folder, name);
        bool exists = *name && platform_stamp(path).file != 0;
        free(path);

        if (exists) {
            return true;
        }
    }

    return false;
}

// The nearest folder with one of the language's project files, or else the folder that the file is in.
static char *find_root(const Language *language, const char *path) {
    char *folder = copy_text(path);
    char *slash = strrchr(folder, '/');
    size_t own = slash == folder ? 1 : (size_t)(slash - folder);

    while ((slash = strrchr(folder, '/')) && slash != folder) {
        *slash = 0;

        if (holds_root(language, folder)) {
            return folder;
        }
    }

    memcpy(folder, path, own);
    folder[own] = 0;

    return folder;
}

static yyjson_mut_doc *new_message(void) {
    yyjson_mut_doc *message = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *root = yyjson_mut_obj(message);
    yyjson_mut_doc_set_root(message, root);
    yyjson_mut_obj_add_str(message, root, "jsonrpc", "2.0");

    return message;
}

static yyjson_mut_doc *new_call(const char *method, yyjson_mut_val **parameters) {
    yyjson_mut_doc *message = new_message();
    yyjson_mut_val *root = yyjson_mut_doc_get_root(message);
    yyjson_mut_obj_add_str(message, root, "method", method);
    *parameters = yyjson_mut_obj_add_obj(message, root, "params");

    return message;
}

static void send(Server *server, yyjson_mut_doc *message) {
    size_t length;
    char *body = yyjson_mut_write(message, 0, &length);
    yyjson_mut_doc_free(message);

    if (!body) {
        language_report(server->language, "Couldn't write a message for its language server.");
        return;
    }

    char header[64];
    size_t size = (size_t)snprintf(header, sizeof header, "Content-Length: %zu\r\n\r\n", length);
    char *bytes = allocate(size + length);
    memcpy(bytes, header, size);
    memcpy(bytes + size, body, length);
    free(body);
    platform_send(server->process, bytes, size + length);
}

static int send_request(Server *server, yyjson_mut_doc *message) {
    yyjson_mut_obj_add_int(message, yyjson_mut_doc_get_root(message), "id", ++server->last_request);
    send(server, message);

    return server->last_request;
}

static yyjson_mut_doc *new_document_call(const Server *server, const char *method, yyjson_mut_val **parameters,
                                         yyjson_mut_val **document) {
    yyjson_mut_doc *message = new_call(method, parameters);
    *document = yyjson_mut_obj_add_obj(message, *parameters, "textDocument");
    yyjson_mut_obj_add_str(message, *document, "uri", server->uri);

    return message;
}

static void add_text(yyjson_mut_doc *message, yyjson_mut_val *object, const Buffer *text, size_t start, size_t end) {
    size_t length;
    char *bytes = position_text(text, start, end, &length);
    yyjson_mut_obj_add_strncpy(message, object, "text", bytes, length);
    free(bytes);
}

static void add_position(yyjson_mut_doc *message, yyjson_mut_val *object, const char *name, const Buffer *text,
                         size_t offset) {
    Position position = position_at(text, offset);
    yyjson_mut_val *value = yyjson_mut_obj_add_obj(message, object, name);
    yyjson_mut_obj_add_uint(message, value, "line", position.line);
    yyjson_mut_obj_add_uint(message, value, "character", position.unit);
}

static void send_opened(Server *server) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(server, "textDocument/didOpen", &parameters, &document);
    yyjson_mut_obj_add_str(message, document, "languageId", server->language->name);
    yyjson_mut_obj_add_int(message, document, "version", server->version);
    add_text(message, document, server->text, 0, buffer_length(server->text));
    send(server, message);
}

static void send_changed(Server *server, const Buffer *text, Change change) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(server, "textDocument/didChange", &parameters, &document);
    yyjson_mut_obj_add_int(message, document, "version", server->version);
    yyjson_mut_val *changes = yyjson_mut_obj_add_arr(message, parameters, "contentChanges");
    yyjson_mut_val *edit = yyjson_mut_arr_add_obj(message, changes);

    if (server->sync == SYNC_CHANGES) {
        yyjson_mut_val *range = yyjson_mut_obj_add_obj(message, edit, "range");
        add_position(message, range, "start", server->text, change.start);
        add_position(message, range, "end", server->text, change.old_end);
        add_text(message, edit, text, change.start, change.new_end);
    } else {
        add_text(message, edit, text, 0, buffer_length(text));
    }

    send(server, message);
}

static void send_about_document(Server *server, const char *method) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    send(server, new_document_call(server, method, &parameters, &document));
}

static void add_abilities(yyjson_mut_doc *message, yyjson_mut_val *parameters) {
    yyjson_mut_val *abilities = yyjson_mut_obj_add_obj(message, parameters, "capabilities");
    yyjson_mut_val *document = yyjson_mut_obj_add_obj(message, abilities, "textDocument");
    yyjson_mut_val *synchronization = yyjson_mut_obj_add_obj(message, document, "synchronization");
    yyjson_mut_obj_add_bool(message, synchronization, "didSave", true);
    yyjson_mut_val *problems = yyjson_mut_obj_add_obj(message, document, "publishDiagnostics");
    yyjson_mut_obj_add_bool(message, problems, "versionSupport", true);
}

static void send_initialize(Server *server) {
    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("initialize", &parameters);
    char *root = uri_for(server->root);
    const char *name = strrchr(server->root, '/') + 1;
    yyjson_mut_obj_add_null(message, parameters, "processId");
    yyjson_mut_obj_add_str(message, yyjson_mut_obj_add_obj(message, parameters, "clientInfo"), "name", "Swan");
    yyjson_mut_obj_add_strcpy(message, parameters, "rootUri", root);
    yyjson_mut_val *folders = yyjson_mut_obj_add_arr(message, parameters, "workspaceFolders");
    yyjson_mut_val *folder = yyjson_mut_arr_add_obj(message, folders);
    yyjson_mut_obj_add_strcpy(message, folder, "uri", root);
    yyjson_mut_obj_add_str(message, folder, "name", *name ? name : server->root);
    add_abilities(message, parameters);
    server->initialize_request = send_request(server, message);
    free(root);
}

static void receive(void *context, const char *bytes, size_t length);
static void ended(void *context);

static void start(Server *server) {
    const char *arguments[ARGUMENT_LIMIT + 1] = {0};

    for (int i = 0; i < ARGUMENT_LIMIT && (arguments[i] = language_server(server->language, i)); i++) {
    }

    server->starts++;
    server->process = platform_start(arguments, server->root, receive, ended, server);

    if (server->process) {
        send_initialize(server);
    } else {
        char problem[ERROR_LIMIT];
        snprintf(problem, sizeof problem, "Couldn't start its language server, %s.", arguments[0]);
        language_report(server->language, problem);
    }
}

static void clear_problems(Server *server) {
    for (size_t i = 0; i < server->problem_count; i++) {
        free(server->problems[i].message);
    }

    free(server->problems);
    server->problems = NULL;
    server->problem_count = 0;
}

static void forget_program(Server *server) {
    clear_problems(server);
    platform_redraw();
    server->process = NULL;
    server->ready = false;
    inbox_clear(&server->inbox);
}

static void ended(void *context) {
    Server *server = context;
    forget_program(server);
    bool again = server->starts < START_LIMIT;
    language_report(server->language, again ? "Its language server stopped. Starting it again."
                                            : "Its language server keeps stopping, so it stays off.");

    if (again) {
        start(server);
    }
}

static void initialized(Server *server, yyjson_val *result) {
    yyjson_val *abilities = yyjson_obj_get(result, "capabilities");

    if (!abilities) {
        language_report(server->language, "Its language server refused to start.");
        platform_stop(server->process);
        forget_program(server);
        return;
    }

    yyjson_val *sync = yyjson_obj_get(abilities, "textDocumentSync");
    yyjson_val *change = yyjson_is_obj(sync) ? yyjson_obj_get(sync, "change") : sync;
    yyjson_val *save = yyjson_obj_get(sync, "save");
    int kind = yyjson_get_int(change);
    server->sync = kind == SYNC_FULL || kind == SYNC_CHANGES ? (Sync)kind : SYNC_NONE;
    server->wants_saves = yyjson_get_bool(save) || yyjson_is_obj(save);
    yyjson_mut_val *parameters;
    send(server, new_call("initialized", &parameters));
    server->ready = true;
    send_opened(server);
}

// A server may wait for its answer, so every question gets one.
static void answer(Server *server, const char *method, yyjson_val *id, yyjson_val *parameters) {
    yyjson_mut_doc *message = new_message();
    yyjson_mut_val *root = yyjson_mut_doc_get_root(message);
    yyjson_mut_obj_add_val(message, root, "id", yyjson_val_mut_copy(message, id));

    if (strcmp(method, "workspace/configuration") == 0) {
        yyjson_mut_val *settings = yyjson_mut_obj_add_arr(message, root, "result");
        size_t count = yyjson_arr_size(yyjson_obj_get(parameters, "items"));

        for (size_t i = 0; i < count; i++) {
            yyjson_mut_arr_add_null(message, settings);
        }
    } else if (strcmp(method, "client/registerCapability") == 0 ||
               strcmp(method, "client/unregisterCapability") == 0 ||
               strcmp(method, "window/workDoneProgress/create") == 0) {
        yyjson_mut_obj_add_null(message, root, "result");
    } else {
        yyjson_mut_val *error = yyjson_mut_obj_add_obj(message, root, "error");
        yyjson_mut_obj_add_int(message, error, "code", -32601);
        yyjson_mut_obj_add_str(message, error, "message", "Swan doesn't support this.");
    }

    send(server, message);
}

static size_t read_position(const Server *server, yyjson_val *position) {
    return position_offset(server->text, (Position){yyjson_get_uint(yyjson_obj_get(position, "line")),
                                                    yyjson_get_uint(yyjson_obj_get(position, "character"))});
}

static int by_start(const void *a, const void *b) {
    const Problem *x = a;
    const Problem *y = b;

    if (x->start != y->start) {
        return x->start < y->start ? -1 : 1;
    }

    return (int)x->severity - (int)y->severity;
}

static void read_problems(Server *server, yyjson_val *parameters) {
    char *path = path_in(yyjson_get_str(yyjson_obj_get(parameters, "uri")));
    bool ours = path && strcmp(path, server->path) == 0;
    yyjson_val *version = yyjson_obj_get(parameters, "version");
    free(path);

    // The places are those of an older text, and newer ones are on their way.
    if (!ours || (yyjson_is_int(version) && yyjson_get_sint(version) != server->version)) {
        return;
    }

    clear_problems(server);
    yyjson_val *list = yyjson_obj_get(parameters, "diagnostics");
    server->problems = allocate(yyjson_arr_size(list) * sizeof *server->problems);
    yyjson_arr_iter items = yyjson_arr_iter_with(list);

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        const char *message = yyjson_get_str(yyjson_obj_get(item, "message"));
        yyjson_val *range = yyjson_obj_get(item, "range");
        int severity = yyjson_get_int(yyjson_obj_get(item, "severity"));

        if (!message || !range) {
            continue;
        }

        Problem problem = {.start = read_position(server, yyjson_obj_get(range, "start")),
                           .end = read_position(server, yyjson_obj_get(range, "end")),
                           .severity = PROBLEM_ERROR,
                           .message = copy_text(message)};
        problem.severity = severity >= PROBLEM_ERROR && severity <= PROBLEM_HINT ? (Severity)severity : PROBLEM_ERROR;
        problem.end = problem.end < problem.start ? problem.start : problem.end;
        server->problems[server->problem_count++] = problem;
    }

    qsort(server->problems, server->problem_count, sizeof *server->problems, by_start);
    platform_redraw();
}

static void move_problems(Server *server, Change change) {
    size_t kept = 0;

    for (size_t i = 0; i < server->problem_count; i++) {
        Problem problem = server->problems[i];
        bool visible = problem.end > problem.start;

        if (problem.start >= change.old_end) {
            problem.start = problem.start - change.old_end + change.new_end;
        } else if (problem.start > change.start) {
            problem.start = change.new_end;
        }

        if (problem.end >= change.old_end && problem.end > change.start) {
            problem.end = problem.end - change.old_end + change.new_end;
        } else if (problem.end > change.start) {
            problem.end = change.start;
        }

        problem.end = problem.end < problem.start ? problem.start : problem.end;

        if (visible && problem.end == problem.start) {
            free(problem.message);
        } else {
            server->problems[kept++] = problem;
        }
    }

    server->problem_count = kept;
}

static void handle(Server *server, yyjson_val *message) {
    const char *method = yyjson_get_str(yyjson_obj_get(message, "method"));
    yyjson_val *id = yyjson_obj_get(message, "id");
    yyjson_val *parameters = yyjson_obj_get(message, "params");

    if (method && id) {
        answer(server, method, id, parameters);
    } else if (!method && yyjson_is_int(id) && yyjson_get_sint(id) == server->initialize_request) {
        initialized(server, yyjson_obj_get(message, "result"));
    } else if (method && strcmp(method, "textDocument/publishDiagnostics") == 0) {
        read_problems(server, parameters);
    }
}

static void receive(void *context, const char *bytes, size_t length) {
    Server *server = context;
    const char *body;
    size_t size;
    InboxState state = INBOX_WAITING;
    inbox_add(&server->inbox, bytes, length);

    while (server->process && (state = inbox_next(&server->inbox, &body, &size)) == INBOX_MESSAGE) {
        yyjson_doc *message = yyjson_read(body, size, 0);
        handle(server, yyjson_doc_get_root(message));
        yyjson_doc_free(message);
    }

    if (server->process && state == INBOX_BROKEN) {
        language_report(server->language, "Its language server wrote something that isn't a message.");
        platform_stop(server->process);
        forget_program(server);
    }
}

static void set_document(Server *server, const char *path, const Buffer *text) {
    clear_problems(server);
    free(server->path);
    free(server->uri);
    buffer_free(server->text);
    server->path = copy_text(path);
    server->uri = uri_for(path);
    server->text = buffer_copy(text);
    server->version++;
}

Server *server_open(Server *previous, const char *path, const Buffer *text) {
    const Language *language = path && *path == '/' ? language_for(path) : NULL;
    const char *program = language ? language_server(language, 0) : NULL;

    if (!program || buffer_length(text) > TEXT_LIMIT) {
        server_close(previous);
        return NULL;
    }

    if (previous && strcmp(previous->path, path) == 0) {
        server_update(previous, text);
        return previous;
    }

    char *root = find_root(language, path);
    // Languages with the same server share its settings, and so the text itself.
    bool same = previous && language_server(previous->language, 0) == program && strcmp(previous->root, root) == 0;

    if (same && previous->process) {
        free(root);

        if (previous->ready) {
            send_about_document(previous, "textDocument/didClose");
        }

        previous->language = language;
        set_document(previous, path, text);

        if (previous->ready) {
            send_opened(previous);
        }

        return previous;
    }

    server_close(previous);
    Server *server = allocate(sizeof *server);
    *server = (Server){.language = language, .root = root};
    set_document(server, path, text);
    start(server);

    return server;
}

static bool splits_newline(const Buffer *text, size_t offset) {
    char around[2];

    return offset > 0 && buffer_read(text, offset - 1, 2, around) == 2 && memcmp(around, "\r\n", 2) == 0;
}

// Some servers move a position between \r and \n, so a change never starts or ends there.
static Change around_newlines(const Buffer *before, const Buffer *after, Change change) {
    if (splits_newline(before, change.start) || splits_newline(after, change.start)) {
        change.start--;
    }

    if (splits_newline(before, change.old_end)) {
        change.old_end++;
        change.new_end++;
    }

    return change;
}

void server_update(Server *server, const Buffer *text) {
    Change change;

    if (!server || !buffer_difference(server->text, text, &change)) {
        return;
    }

    server->version++;

    if (server->ready && server->sync != SYNC_NONE) {
        send_changed(server, text, around_newlines(server->text, text, change));
    }

    move_problems(server, change);
    buffer_free(server->text);
    server->text = buffer_copy(text);
}

const Problem *server_problems(const Server *server, size_t *count) {
    *count = server ? server->problem_count : 0;

    return server ? server->problems : NULL;
}

void server_saved(Server *server) {
    if (server && server->ready && server->wants_saves) {
        send_about_document(server, "textDocument/didSave");
    }
}

void server_close(Server *server) {
    if (!server) {
        return;
    }

    if (server->process) {
        yyjson_mut_doc *shutdown = new_message();
        yyjson_mut_obj_add_str(shutdown, yyjson_mut_doc_get_root(shutdown), "method", "shutdown");
        send_request(server, shutdown);
        yyjson_mut_doc *leave = new_message();
        yyjson_mut_obj_add_str(leave, yyjson_mut_doc_get_root(leave), "method", "exit");
        send(server, leave);
        platform_stop(server->process);
    }

    clear_problems(server);
    inbox_clear(&server->inbox);
    buffer_free(server->text);
    free(server->root);
    free(server->path);
    free(server->uri);
    free(server);
}
