#include "questions.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"

#include <string.h>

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

void read_description(Server *server, yyjson_val *result) {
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

void read_definition(Server *server, yyjson_val *result) {
    yyjson_val *place = yyjson_is_arr(result) ? yyjson_arr_get_first(result) : result;
    char *path = path_in(yyjson_get_str(yyjson_obj_get(place, "uri")));
    server->define_request = 0;
    server->defined(path, position_in(yyjson_obj_get(yyjson_obj_get(place, "range"), "start")));
    free(path);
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
