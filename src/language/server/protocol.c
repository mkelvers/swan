#include "protocol.h"

#include "editor/text/allocate.h"

yyjson_mut_doc *new_message(void) {
    yyjson_mut_doc *message = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *root = yyjson_mut_obj(message);
    yyjson_mut_doc_set_root(message, root);
    yyjson_mut_obj_add_str(message, root, "jsonrpc", "2.0");

    return message;
}

yyjson_mut_doc *new_call(const char *method, yyjson_mut_val **parameters) {
    yyjson_mut_doc *message = new_message();
    yyjson_mut_val *root = yyjson_mut_doc_get_root(message);
    yyjson_mut_obj_add_str(message, root, "method", method);
    *parameters = yyjson_mut_obj_add_obj(message, root, "params");

    return message;
}

yyjson_mut_doc *new_document_call(const Document *about, const char *method, yyjson_mut_val **parameters,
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

void add_position(yyjson_mut_doc *message, yyjson_mut_val *object, const char *name, const Buffer *text,
                  size_t offset) {
    Position position = position_at(text, offset);
    yyjson_mut_val *value = yyjson_mut_obj_add_obj(message, object, name);
    yyjson_mut_obj_add_uint(message, value, "line", position.line);
    yyjson_mut_obj_add_uint(message, value, "character", position.unit);
}

static WrittenMessage write_message(yyjson_mut_doc *message) {
    size_t length;
    char *body = yyjson_mut_write(message, 0, &length);
    yyjson_mut_doc_free(message);

    if (!body) {
        return (WrittenMessage){0};
    }

    char header[64];
    size_t size = (size_t)snprintf(header, sizeof header, "Content-Length: %zu\r\n\r\n", length);
    char *bytes = allocate(size + length);
    memcpy(bytes, header, size);
    memcpy(bytes + size, body, length);
    free(body);

    return (WrittenMessage){bytes, size + length};
}

static void send_written(Server *server, WrittenMessage message) {
    if (message.bytes) {
        platform_send(server->process, message.bytes, message.length);
    } else {
        language_report(server->language, "Couldn't write a message for its language server.");
    }
}

void send_message(Server *server, yyjson_mut_doc *message) {
    send_written(server, write_message(message));
}

int send_request(Server *server, yyjson_mut_doc *message) {
    yyjson_mut_obj_add_int(message, yyjson_mut_doc_get_root(message), "id", ++server->last_request);
    send_message(server, message);

    return server->last_request;
}

// As JSON between two commas, or NULL if a path isn't UTF-8. The caller frees it.
static char *write_options(const Server *server) {
    yyjson_mut_doc *list = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *words = yyjson_mut_arr(list);
    yyjson_mut_doc_set_root(list, words);

    for (size_t i = 0; i < server->header_count; i++) {
        yyjson_mut_arr_add_str(list, words, server->headers[i]);
    }

    size_t length;
    char *text = yyjson_mut_write(list, 0, &length);
    yyjson_mut_doc_free(list);

    if (text) {
        length -= strlen("[]");
        memmove(text, text + 1, length);
        text[length] = 0;
    }

    return text;
}

static void add_command(yyjson_mut_doc *message, yyjson_mut_val *commands, const Server *server, const char *options,
                        const char *path) {
    yyjson_mut_val *command = yyjson_mut_obj_add_obj(message, commands, path);
    yyjson_mut_obj_add_str(message, command, "workingDirectory", server->root);
    yyjson_mut_val *words = yyjson_mut_obj_add_arr(message, command, "compilationCommand");
    yyjson_mut_arr_add_str(message, words, "clang");
    const Language *language = language_for(path);
    const char *name = language ? language_for_clang(language) : NULL;
    char option[32];
    snprintf(option, sizeof option, "-x%s", name ? name : "c");
    // Otherwise clangd takes headers for another language, whose names are never the same as those in C.
    yyjson_mut_arr_add_strcpy(message, words, option);

    if (name && strcmp(name, "c") != 0) {
        yyjson_mut_arr_add_str(message, words, "-fobjc-arc");
    }

    if (*options) {
        // With a value for each option of each file, a large project blocks the main thread for too long.
        yyjson_mut_arr_add_val(words, yyjson_mut_raw(message, options));
    }

    yyjson_mut_arr_add_str(message, words, "-c");
    yyjson_mut_arr_add_str(message, words, path);
}

void send_commands(Server *server, const ReadFile *files, size_t count) {
    char *options = write_options(server);

    if (!options) {
        send_written(server, (WrittenMessage){0});
        return;
    }

    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("workspace/didChangeConfiguration", &parameters);
    yyjson_mut_val *settings = yyjson_mut_obj_add_obj(message, parameters, "settings");
    yyjson_mut_val *commands = yyjson_mut_obj_add_obj(message, settings, "compilationDatabaseChanges");

    for (size_t i = 0; i < count; i++) {
        add_command(message, commands, server, options, files[i].path);
    }

    send_message(server, message);
    free(options);
}

void send_command(Server *server, char *path) {
    send_commands(server, &(ReadFile){.path = path}, 1);
}

WrittenMessage write_opened(const Document *opened) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(opened, "textDocument/didOpen", &parameters, &document);
    yyjson_mut_obj_add_str(message, document, "languageId", language_id(opened->language));
    yyjson_mut_obj_add_int(message, document, "version", opened->version);
    add_text(message, document, opened->text, 0, buffer_length(opened->text));

    return write_message(message);
}

void send_written_opened(Server *server, const Document *opened, WrittenMessage message) {
    if (server->knows_headers) {
        send_command(server, opened->path);
    }

    send_written(server, message);
}

void send_opened(Server *server, const Document *opened) {
    send_written_opened(server, opened, write_opened(opened));
}

void send_changed(Server *server, const Buffer *text, Change change) {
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

    send_message(server, message);
}

void send_about_document(Server *server, const Document *about, const char *method) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    send_message(server, new_document_call(about, method, &parameters, &document));
}

Position position_in(yyjson_val *position) {
    return (Position){yyjson_get_uint(yyjson_obj_get(position, "line")),
                      yyjson_get_uint(yyjson_obj_get(position, "character"))};
}

size_t read_position(const Buffer *text, yyjson_val *position) {
    return position_offset(text, position_in(position));
}

static int by_range(const void *left, const void *right) {
    const RangedItem *a = left;
    const RangedItem *b = right;

    if (a->start.line != b->start.line) {
        return a->start.line < b->start.line ? -1 : 1;
    }

    if (a->start.unit != b->start.unit) {
        return a->start.unit < b->start.unit ? -1 : 1;
    }

    return a->item < b->item ? -1 : a->item > b->item;
}

RangedItem *read_ranges(yyjson_val *list, size_t *count) {
    RangedItem *ranges = allocate(yyjson_arr_size(list) * sizeof *ranges);
    yyjson_arr_iter items = yyjson_arr_iter_with(list);
    *count = 0;

    for (yyjson_val *item; (item = yyjson_arr_iter_next(&items));) {
        yyjson_val *range = yyjson_obj_get(item, "range");

        if (range) {
            ranges[(*count)++] = (RangedItem){item, position_in(yyjson_obj_get(range, "start")),
                                              position_in(yyjson_obj_get(range, "end"))};
        }
    }

    qsort(ranges, *count, sizeof *ranges, by_range);

    return ranges;
}
