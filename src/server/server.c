#include "server.h"

#include "messages.h"
#include "platform.h"
#include "positions.h"
#include "syntax/languages.h"
#include "text/allocate.h"
#include "text/walk.h"

#include <string.h>
#include <yyjson.h>

enum { TEXT_LIMIT = 16 * 1024 * 1024, ARGUMENT_LIMIT = 32, START_LIMIT = 3 };

typedef enum {
    SYNC_NONE,
    SYNC_FULL,
    SYNC_CHANGES,
} Sync;

typedef struct {
    const Language *language;
    char *path; // NULL if none is open.
    char *uri;
    Buffer *text;
    int version;
    Problem *problems;
    size_t problem_count;
} Document;

struct Server {
    const Language *language;
    char *root;
    Document edited;
    Document shown;

    PlatformProcess *process; // NULL if it couldn't start or gave up.
    int starts;
    Inbox inbox;
    bool ready;
    Sync sync;
    bool wants_saves;
    int last_request;
    int initialize_request;

    bool suggests;
    char triggers[32];
    int suggest_request; // 0 if no answer is expected.
    Buffer *suggest_text;
    size_t suggest_offset;
    void (*suggested)(void);
    size_t answer_offset;
    size_t answer_length;
    yyjson_doc *suggest_answer; // The suggestions point into it.
    Suggestion *suggestions;
    size_t suggestion_count;
    bool suggestions_incomplete;

    bool describes;
    bool defines;
    int describe_request;
    int define_request;
    void (*described)(const char *text);
    void (*defined)(const char *path, Position position);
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
static char *find_root(const Language *language, const char *path, bool *in_project) {
    *in_project = true;
    char *folder = copy_text(path);
    char *slash = strrchr(folder, '/');
    size_t own = slash == folder ? 1 : (size_t)(slash - folder);

    while ((slash = strrchr(folder, '/')) && slash != folder) {
        *slash = 0;

        if (holds_root(language, folder)) {
            return folder;
        }
    }

    *in_project = false;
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

static yyjson_mut_doc *new_document_call(const Document *about, const char *method, yyjson_mut_val **parameters,
                                         yyjson_mut_val **document) {
    yyjson_mut_doc *message = new_call(method, parameters);
    *document = yyjson_mut_obj_add_obj(message, *parameters, "textDocument");
    yyjson_mut_obj_add_str(message, *document, "uri", about->uri);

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

static void send_opened(Server *server, const Document *opened) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(opened, "textDocument/didOpen", &parameters, &document);
    yyjson_mut_obj_add_str(message, document, "languageId", opened->language->name);
    yyjson_mut_obj_add_int(message, document, "version", opened->version);
    add_text(message, document, opened->text, 0, buffer_length(opened->text));
    send(server, message);
}

static void send_changed(Server *server, const Buffer *text, Change change) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(&server->edited, "textDocument/didChange", &parameters, &document);
    yyjson_mut_obj_add_int(message, document, "version", server->edited.version);
    yyjson_mut_val *changes = yyjson_mut_obj_add_arr(message, parameters, "contentChanges");
    yyjson_mut_val *edit = yyjson_mut_arr_add_obj(message, changes);

    if (server->sync == SYNC_CHANGES) {
        yyjson_mut_val *range = yyjson_mut_obj_add_obj(message, edit, "range");
        add_position(message, range, "start", server->edited.text, change.start);
        add_position(message, range, "end", server->edited.text, change.old_end);
        add_text(message, edit, text, change.start, change.new_end);
    } else {
        add_text(message, edit, text, 0, buffer_length(text));
    }

    send(server, message);
}

static void send_about_document(Server *server, const Document *about, const char *method) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    send(server, new_document_call(about, method, &parameters, &document));
}

static void add_abilities(yyjson_mut_doc *message, yyjson_mut_val *parameters) {
    yyjson_mut_val *abilities = yyjson_mut_obj_add_obj(message, parameters, "capabilities");
    yyjson_mut_val *document = yyjson_mut_obj_add_obj(message, abilities, "textDocument");
    yyjson_mut_val *synchronization = yyjson_mut_obj_add_obj(message, document, "synchronization");
    yyjson_mut_obj_add_bool(message, synchronization, "didSave", true);
    yyjson_mut_val *problems = yyjson_mut_obj_add_obj(message, document, "publishDiagnostics");
    yyjson_mut_obj_add_bool(message, problems, "versionSupport", true);
    yyjson_mut_val *suggestions = yyjson_mut_obj_add_obj(message, document, "completion");
    yyjson_mut_obj_add_bool(message, suggestions, "contextSupport", true);
    yyjson_mut_val *item = yyjson_mut_obj_add_obj(message, suggestions, "completionItem");
    yyjson_mut_obj_add_bool(message, item, "snippetSupport", false);
    yyjson_mut_val *description = yyjson_mut_obj_add_obj(message, document, "hover");
    yyjson_mut_val *formats = yyjson_mut_obj_add_arr(message, description, "contentFormat");
    yyjson_mut_arr_add_str(message, formats, "plaintext");
    yyjson_mut_val *definition = yyjson_mut_obj_add_obj(message, document, "definition");
    yyjson_mut_obj_add_bool(message, definition, "linkSupport", false);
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

static void clear_problems(Document *document) {
    for (size_t i = 0; i < document->problem_count; i++) {
        free(document->problems[i].message);
    }

    free(document->problems);
    document->problems = NULL;
    document->problem_count = 0;
}

static void clear_suggestions(Server *server) {
    for (size_t i = 0; i < server->suggestion_count; i++) {
        free(server->suggestions[i].edits);
    }

    free(server->suggestions);
    server->suggestions = NULL;
    server->suggestion_count = 0;
    yyjson_doc_free(server->suggest_answer);
    server->suggest_answer = NULL;
}

static void forget_question(Server *server) {
    if (server->suggest_request) {
        buffer_free(server->suggest_text);
        server->suggest_request = 0;
    }
}

static void forget_program(Server *server) {
    forget_question(server);
    clear_suggestions(server);
    clear_problems(&server->edited);
    clear_problems(&server->shown);
    platform_redraw();

    if (server->suggested) {
        server->suggested();
    }

    server->process = NULL;
    server->ready = false;
    server->describe_request = 0;
    server->define_request = 0;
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

// Some say true, and some describe what they can do.
static bool is_offered(yyjson_val *abilities, const char *name) {
    yyjson_val *ability = yyjson_obj_get(abilities, name);

    return yyjson_get_bool(ability) || yyjson_is_obj(ability);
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
    yyjson_val *suggestions = yyjson_obj_get(abilities, "completionProvider");
    yyjson_arr_iter triggers = yyjson_arr_iter_with(yyjson_obj_get(suggestions, "triggerCharacters"));
    server->suggests = yyjson_is_obj(suggestions);
    size_t length = 0;

    for (yyjson_val *trigger; (trigger = yyjson_arr_iter_next(&triggers)) && length + 1 < sizeof server->triggers;) {
        if (yyjson_get_len(trigger) == 1) {
            server->triggers[length++] = *yyjson_get_str(trigger);
        }
    }

    server->triggers[length] = 0;
    server->describes = is_offered(abilities, "hoverProvider");
    server->defines = is_offered(abilities, "definitionProvider");
    yyjson_mut_val *parameters;
    send(server, new_call("initialized", &parameters));
    server->ready = true;
    send_opened(server, &server->edited);

    if (server->shown.path) {
        send_opened(server, &server->shown);
    }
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

static Position position_in(yyjson_val *position) {
    return (Position){yyjson_get_uint(yyjson_obj_get(position, "line")),
                      yyjson_get_uint(yyjson_obj_get(position, "character"))};
}

static size_t read_position(const Buffer *text, yyjson_val *position) {
    return position_offset(text, position_in(position));
}

static Kind kind_of(int kind) {
    enum {
        METHOD = 2,
        FUNCTION,
        CONSTRUCTOR,
        CLASS = 7,
        INTERFACE,
        VALUE = 12,
        ENUMERATION,
        KEYWORD,
        FILE_NAME = 17,
        FOLDER = 19,
        MEMBER,
        CONSTANT,
        STRUCTURE,
        TYPE_PARAMETER = 25,
    };

    switch (kind) {
    case METHOD:
    case FUNCTION:
    case CONSTRUCTOR:
        return KIND_FUNCTION;
    case CLASS:
    case INTERFACE:
    case ENUMERATION:
    case STRUCTURE:
    case TYPE_PARAMETER:
        return KIND_TYPE;
    case VALUE:
    case MEMBER:
    case CONSTANT:
        return KIND_CONSTANT;
    case KEYWORD:
        return KIND_KEYWORD;
    case FILE_NAME:
    case FOLDER:
        return KIND_STRING;
    default:
        return KIND_TEXT;
    }
}

static TextEdit read_edit(const Buffer *text, yyjson_val *edit) {
    yyjson_val *range = yyjson_obj_get(edit, "range");

    return (TextEdit){read_position(text, yyjson_obj_get(range, "start")),
                      read_position(text, yyjson_obj_get(range, "end")), yyjson_get_str(yyjson_obj_get(edit, "newText"))};
}

static size_t word_start(const Buffer *text, size_t offset) {
    while (offset > 0) {
        size_t previous = walk_previous(text, offset);

        if (!walk_is_word(text, previous)) {
            break;
        }

        offset = previous;
    }

    return offset;
}

static bool is_edit(const Buffer *text, TextEdit edit) {
    return edit.text && edit.start <= edit.end && edit.end <= buffer_length(text);
}

static bool read_suggestion(const Server *server, yyjson_val *item, size_t start_of_word, Suggestion *suggestion) {
    const Buffer *text = server->suggest_text;
    const char *label = yyjson_get_str(yyjson_obj_get(item, "label"));
    const char *filter = yyjson_get_str(yyjson_obj_get(item, "filterText"));
    const char *order = yyjson_get_str(yyjson_obj_get(item, "sortText"));
    const char *plain = yyjson_get_str(yyjson_obj_get(item, "insertText"));
    yyjson_val *edit = yyjson_obj_get(item, "textEdit");
    yyjson_val *others = yyjson_obj_get(item, "additionalTextEdits");

    if (!label) {
        return false;
    }

    TextEdit main = edit ? read_edit(text, edit)
                         : (TextEdit){start_of_word, server->suggest_offset, plain ? plain : label};

    if (!is_edit(text, main) || main.start > server->suggest_offset || main.end < server->suggest_offset) {
        return false;
    }

    *suggestion = (Suggestion){.label = label + strspn(label, " "),
                               .detail = yyjson_get_str(yyjson_obj_get(item, "detail")),
                               .filter = filter ? filter : label,
                               .order = order ? order : label,
                               .kind = kind_of(yyjson_get_int(yyjson_obj_get(item, "kind"))),
                               .edits = allocate((yyjson_arr_size(others) + 1) * sizeof(TextEdit)),
                               .edit_count = 1};
    suggestion->edits[0] = main;
    yyjson_arr_iter edits = yyjson_arr_iter_with(others);

    for (yyjson_val *other; (other = yyjson_arr_iter_next(&edits));) {
        TextEdit next = read_edit(text, other);

        if (is_edit(text, next)) {
            suggestion->edits[suggestion->edit_count++] = next;
        }
    }

    return true;
}

// Takes the message.
static void read_suggestions(Server *server, yyjson_doc *message) {
    yyjson_val *result = yyjson_obj_get(yyjson_doc_get_root(message), "result");
    yyjson_val *list = yyjson_is_arr(result) ? result : yyjson_obj_get(result, "items");
    yyjson_arr_iter items = yyjson_arr_iter_with(list);
    size_t start = word_start(server->suggest_text, server->suggest_offset);
    clear_suggestions(server);
    server->suggest_answer = message;
    server->answer_offset = server->suggest_offset;
    server->answer_length = buffer_length(server->suggest_text);
    server->suggestions = allocate(yyjson_arr_size(list) * sizeof *server->suggestions);
    server->suggestions_incomplete = yyjson_get_bool(yyjson_obj_get(result, "isIncomplete"));

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        server->suggestion_count += read_suggestion(server, item, start, &server->suggestions[server->suggestion_count]);
    }

    forget_question(server);
    server->suggested();
}

static int by_start(const void *a, const void *b) {
    const Problem *x = a;
    const Problem *y = b;

    if (x->start != y->start) {
        return x->start < y->start ? -1 : 1;
    }

    return (int)x->severity - (int)y->severity;
}

static Document *find_document(Server *server, const char *path) {
    if (path && strcmp(path, server->edited.path) == 0) {
        return &server->edited;
    }

    return path && server->shown.path && strcmp(path, server->shown.path) == 0 ? &server->shown : NULL;
}

static void read_problems(Server *server, yyjson_val *parameters) {
    char *path = path_in(yyjson_get_str(yyjson_obj_get(parameters, "uri")));
    Document *document = find_document(server, path);
    yyjson_val *version = yyjson_obj_get(parameters, "version");
    free(path);

    // The places are those of an older text, and newer ones are on their way.
    if (!document || (yyjson_is_int(version) && yyjson_get_sint(version) != document->version)) {
        return;
    }

    clear_problems(document);
    yyjson_val *list = yyjson_obj_get(parameters, "diagnostics");
    document->problems = allocate(yyjson_arr_size(list) * sizeof *document->problems);
    yyjson_arr_iter items = yyjson_arr_iter_with(list);

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        const char *message = yyjson_get_str(yyjson_obj_get(item, "message"));
        yyjson_val *range = yyjson_obj_get(item, "range");
        int severity = yyjson_get_int(yyjson_obj_get(item, "severity"));

        if (!message || !range) {
            continue;
        }

        Problem problem = {.start = read_position(document->text, yyjson_obj_get(range, "start")),
                           .end = read_position(document->text, yyjson_obj_get(range, "end")),
                           .severity = PROBLEM_ERROR,
                           .message = copy_text(message)};
        problem.severity = severity >= PROBLEM_ERROR && severity <= PROBLEM_HINT ? (Severity)severity : PROBLEM_ERROR;
        problem.end = problem.end < problem.start ? problem.start : problem.end;
        document->problems[document->problem_count++] = problem;
    }

    qsort(document->problems, document->problem_count, sizeof *document->problems, by_start);
    platform_redraw();
}

static void move_problems(Document *document, Change change) {
    size_t kept = 0;

    for (size_t i = 0; i < document->problem_count; i++) {
        Problem problem = document->problems[i];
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
            document->problems[kept++] = problem;
        }
    }

    document->problem_count = kept;
}

static char *add_paragraph(char *text, yyjson_val *part) {
    const char *more = yyjson_is_str(part) ? yyjson_get_str(part) : yyjson_get_str(yyjson_obj_get(part, "value"));

    if (!more || !*more) {
        return text;
    }

    size_t length = text ? strlen(text) : 0;
    size_t size = length + strlen(more) + sizeof "\n\n";
    text = reallocate(text, size);
    snprintf(text + length, size - length, "%s%s", length ? "\n\n" : "", more);

    return text;
}

static void read_description(Server *server, yyjson_val *result) {
    yyjson_val *contents = yyjson_obj_get(result, "contents");
    char *text = yyjson_is_arr(contents) ? NULL : add_paragraph(NULL, contents);
    yyjson_arr_iter parts = yyjson_arr_iter_with(contents);

    for (yyjson_val *part; (part = yyjson_arr_iter_next(&parts));) {
        text = add_paragraph(text, part);
    }

    server->describe_request = 0;
    server->described(text);
    free(text);
}

static void read_definition(Server *server, yyjson_val *result) {
    yyjson_val *place = yyjson_is_arr(result) ? yyjson_arr_get_first(result) : result;
    char *path = path_in(yyjson_get_str(yyjson_obj_get(place, "uri")));
    server->define_request = 0;
    server->defined(path, position_in(yyjson_obj_get(yyjson_obj_get(place, "range"), "start")));
    free(path);
}

// Returns true if it keeps the message.
static bool handle(Server *server, yyjson_doc *document) {
    yyjson_val *message = yyjson_doc_get_root(document);
    const char *method = yyjson_get_str(yyjson_obj_get(message, "method"));
    yyjson_val *id = yyjson_obj_get(message, "id");
    yyjson_val *parameters = yyjson_obj_get(message, "params");
    yyjson_val *result = yyjson_obj_get(message, "result");

    if (method && id) {
        answer(server, method, id, parameters);
        return false;
    }

    if (method) {
        if (strcmp(method, "textDocument/publishDiagnostics") == 0) {
            read_problems(server, parameters);
        }

        return false;
    }

    // 0 stands for no question.
    int request = yyjson_is_int(id) ? yyjson_get_int(id) : 0;

    if (request == 0) {
        return false;
    }

    if (request == server->initialize_request) {
        server->initialize_request = 0;
        initialized(server, result);
    } else if (request == server->suggest_request) {
        read_suggestions(server, document);
        return true;
    } else if (request == server->describe_request) {
        read_description(server, result);
    } else if (request == server->define_request) {
        read_definition(server, result);
    }

    return false;
}

static void receive(void *context, const char *bytes, size_t length) {
    Server *server = context;
    const char *body;
    size_t size;
    InboxState state = INBOX_WAITING;
    inbox_add(&server->inbox, bytes, length);

    while (server->process && (state = inbox_next(&server->inbox, &body, &size)) == INBOX_MESSAGE) {
        yyjson_doc *message = yyjson_read(body, size, 0);

        if (!handle(server, message)) {
            yyjson_doc_free(message);
        }
    }

    if (server->process && state == INBOX_BROKEN) {
        language_report(server->language, "Its language server wrote something that isn't a message.");
        platform_stop(server->process);
        forget_program(server);
    }
}

static void clear_document(Document *document) {
    clear_problems(document);
    free(document->path);
    free(document->uri);
    buffer_free(document->text);
    document->path = NULL;
    document->uri = NULL;
    document->text = NULL;
}

static void open_document(Server *server, Document *document, const Language *language, const char *path,
                          const Buffer *text) {
    document->language = language;
    document->path = copy_text(path);
    document->uri = uri_for(path);
    document->text = buffer_copy(text);
    document->version++;

    if (server->ready) {
        send_opened(server, document);
    }
}

static void close_document(Server *server, Document *document) {
    server->describe_request = 0;
    server->define_request = 0;

    if (document->path && server->ready) {
        send_about_document(server, document, "textDocument/didClose");
    }

    clear_document(document);
}

Server *server_open(Server *previous, const char *path, const Buffer *text) {
    const Language *language = path && *path == '/' ? language_for(path) : NULL;
    const char *program = language ? language_server(language, 0) : NULL;

    if (!program || buffer_length(text) > TEXT_LIMIT) {
        server_close(previous);
        return NULL;
    }

    if (previous && strcmp(previous->edited.path, path) == 0) {
        server_update(previous, text);
        return previous;
    }

    bool in_project;
    char *root = find_root(language, path, &in_project);
    // Languages with the same server share its settings, and so the text itself.
    bool same = previous && language_server(previous->language, 0) == program &&
                (!in_project || strcmp(previous->root, root) == 0);

    if (same && previous->process) {
        free(root);
        server_forget_suggestions(previous);
        close_document(previous, &previous->shown);
        close_document(previous, &previous->edited);
        previous->language = language;
        open_document(previous, &previous->edited, language, path, text);

        return previous;
    }

    server_close(previous);
    Server *server = allocate(sizeof *server);
    *server = (Server){.language = language, .root = root};
    open_document(server, &server->edited, language, path, text);
    start(server);

    return server;
}

void server_show(Server *server, const char *path, const Buffer *text) {
    if (!server) {
        return;
    }

    close_document(server, &server->shown);
    const Language *language = path ? language_for(path) : NULL;
    bool same = language && language_server(language, 0) == language_server(server->language, 0);

    if (same && strcmp(path, server->edited.path) != 0 && buffer_length(text) <= TEXT_LIMIT) {
        open_document(server, &server->shown, language, path, text);
    }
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

    if (!server || !buffer_difference(server->edited.text, text, &change)) {
        return;
    }

    server->edited.version++;
    server->describe_request = 0;
    server->define_request = 0;

    if (server->ready && server->sync != SYNC_NONE) {
        send_changed(server, text, around_newlines(server->edited.text, text, change));
    }

    move_problems(&server->edited, change);
    buffer_free(server->edited.text);
    server->edited.text = buffer_copy(text);
}

const Problem *server_problems(Server *server, const char *path, size_t *count) {
    const Document *document = server ? find_document(server, path) : NULL;
    *count = document ? document->problem_count : 0;

    return document ? document->problems : NULL;
}

bool server_triggers(const Server *server, char typed) {
    return server && server->ready && typed && strchr(server->triggers, typed);
}

TextEdit server_edit_now(const Server *server, TextEdit edit) {
    size_t length = buffer_length(server->edited.text);
    size_t head = server->answer_offset + length - server->answer_length;
    edit.start = edit.start >= server->answer_offset ? edit.start + length - server->answer_length : edit.start;
    edit.end = edit.end >= server->answer_offset ? edit.end + length - server->answer_length : edit.end;
    edit.start = edit.start > head && edit.end <= head ? head : edit.start;

    return edit;
}

static void cancel_question(Server *server) {
    if (server->suggest_request) {
        yyjson_mut_val *parameters;
        yyjson_mut_doc *message = new_call("$/cancelRequest", &parameters);
        yyjson_mut_obj_add_int(message, parameters, "id", server->suggest_request);
        send(server, message);
    }

    forget_question(server);
}

void server_forget_suggestions(Server *server) {
    if (server) {
        cancel_question(server);
        clear_suggestions(server);
    }
}

bool server_suggest(Server *server, size_t offset, char trigger, void (*answered)(void)) {
    if (!server || !server->ready || !server->suggests) {
        return false;
    }

    cancel_question(server);
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(&server->edited, "textDocument/completion", &parameters, &document);
    add_position(message, parameters, "position", server->edited.text, offset);
    yyjson_mut_val *reason = yyjson_mut_obj_add_obj(message, parameters, "context");
    yyjson_mut_obj_add_int(message, reason, "triggerKind", trigger ? 2 : 1);

    if (trigger) {
        yyjson_mut_obj_add_strncpy(message, reason, "triggerCharacter", &trigger, 1);
    }

    server->suggest_text = buffer_copy(server->edited.text);
    server->suggest_offset = offset;
    server->suggested = answered;
    server->suggest_request = send_request(server, message);

    return true;
}

static int ask_about(Server *server, const Document *about, const char *method, size_t offset) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(about, method, &parameters, &document);
    add_position(message, parameters, "position", about->text, offset);

    return send_request(server, message);
}

bool server_describe(Server *server, const char *path, size_t offset, void (*answered)(const char *text)) {
    const Document *document = server ? find_document(server, path) : NULL;

    if (!document || !server->ready || !server->describes) {
        return false;
    }

    server->described = answered;
    server->describe_request = ask_about(server, document, "textDocument/hover", offset);

    return true;
}

bool server_define(Server *server, const char *path, size_t offset,
                   void (*answered)(const char *path, Position position)) {
    const Document *document = server ? find_document(server, path) : NULL;

    if (!document || !server->ready || !server->defines) {
        return false;
    }

    server->defined = answered;
    server->define_request = ask_about(server, document, "textDocument/definition", offset);

    return true;
}

const Suggestion *server_suggestions(const Server *server, size_t *count, bool *incomplete) {
    *count = server ? server->suggestion_count : 0;
    *incomplete = server && server->suggestions_incomplete;

    return server ? server->suggestions : NULL;
}

void server_saved(Server *server) {
    if (server && server->ready && server->wants_saves) {
        send_about_document(server, &server->edited, "textDocument/didSave");
    }
}

void server_close(Server *server) {
    if (!server) {
        return;
    }

    if (server->process) {
        forget_question(server);
        yyjson_mut_doc *shutdown = new_message();
        yyjson_mut_obj_add_str(shutdown, yyjson_mut_doc_get_root(shutdown), "method", "shutdown");
        send_request(server, shutdown);
        yyjson_mut_doc *leave = new_message();
        yyjson_mut_obj_add_str(leave, yyjson_mut_doc_get_root(leave), "method", "exit");
        send(server, leave);
        platform_stop(server->process);
    }

    clear_document(&server->edited);
    clear_document(&server->shown);
    clear_suggestions(server);
    inbox_clear(&server->inbox);
    free(server->root);
    free(server);
}
