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

void send_message(Server *server, yyjson_mut_doc *message) {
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

int send_request(Server *server, yyjson_mut_doc *message) {
    yyjson_mut_obj_add_int(message, yyjson_mut_doc_get_root(message), "id", ++server->last_request);
    send_message(server, message);

    return server->last_request;
}

// Returns the list for the words of the command. The path and the folder have to outlive the message.
static yyjson_mut_val *add_words(yyjson_mut_doc *message, yyjson_mut_val *commands, const char *path,
                                 const char *folder) {
    yyjson_mut_val *command = yyjson_mut_obj_add_obj(message, commands, path);
    yyjson_mut_obj_add_str(message, command, "workingDirectory", folder);

    return yyjson_mut_obj_add_arr(message, command, "compilationCommand");
}

static yyjson_mut_doc *new_commands(yyjson_mut_val **commands) {
    yyjson_mut_val *parameters;
    yyjson_mut_doc *message = new_call("workspace/didChangeConfiguration", &parameters);
    yyjson_mut_val *settings = yyjson_mut_obj_add_obj(message, parameters, "settings");
    *commands = yyjson_mut_obj_add_obj(message, settings, "compilationDatabaseChanges");

    return message;
}

static void add_command(yyjson_mut_doc *message, yyjson_mut_val *commands, const Server *server, const ReadFile *file) {
    yyjson_mut_val *words = add_words(message, commands, file->path, server->root);
    yyjson_mut_arr_add_str(message, words, "clang");
    const char *name = language_for_clang(file->language);
    char option[32];
    snprintf(option, sizeof option, "-x%s", name ? name : "c");
    // Otherwise clangd takes headers for another language, whose names are never the same as those in C.
    yyjson_mut_arr_add_strcpy(message, words, option);

    if (name && strcmp(name, "c") != 0) {
        yyjson_mut_arr_add_str(message, words, "-fobjc-arc");
    }

    for (size_t i = 0; i < server->header_count; i++) {
        yyjson_mut_arr_add_str(message, words, server->headers[i]);
    }

    yyjson_mut_arr_add_str(message, words, "-c");
    yyjson_mut_arr_add_str(message, words, file->path);
}

void send_commands(Server *server, const ReadFile *files, size_t count) {
    yyjson_mut_val *commands;
    yyjson_mut_doc *message = new_commands(&commands);

    for (size_t i = 0; i < count; i++) {
        add_command(message, commands, server, &files[i]);
    }

    send_message(server, message);
}

void send_command(Server *server, const Language *language, char *path) {
    send_commands(server, &(ReadFile){.path = path, .language = language}, 1);
}

void send_borrowed(Server *server, const char *path, const CompileCommand *command) {
    yyjson_mut_val *commands;
    yyjson_mut_doc *message = new_commands(&commands);
    yyjson_mut_val *words = add_words(message, commands, path, command->folder);

    for (size_t i = 0; i < command->count; i++) {
        yyjson_mut_arr_add_str(message, words, command->words[i]);
    }

    send_message(server, message);
}

void send_opened(Server *server, const Document *opened) {
    if (server->knows_headers) {
        send_command(server, opened->language, opened->path);
    }

    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(opened, "textDocument/didOpen", &parameters, &document);
    yyjson_mut_obj_add_str(message, document, "languageId", opened->language->name);
    yyjson_mut_obj_add_int(message, document, "version", opened->version);
    add_text(message, document, opened->text, 0, buffer_length(opened->text));
    send_message(server, message);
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
