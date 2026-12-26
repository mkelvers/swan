#include "questions.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"

#include <string.h>

// Longer than any in the code, so that none of them ends it.
static size_t fence_for(const char *code) {
    size_t longest = 2;

    for (; *code; code++) {
        size_t length = strspn(code, "`");
        longest = length > longest ? length : longest;
        code += length > 0 ? length - 1 : 0;
    }

    return longest + 1;
}

static char *fenced(const char *language, const char *code) {
    size_t fence = fence_for(code);
    size_t size = 2 * fence + strlen(language) + strlen(code) + sizeof "\n\n";
    char *marks = allocate(fence + 1);
    char *text = allocate(size);
    memset(marks, '`', fence);
    marks[fence] = 0;
    snprintf(text, size, "%s%s\n%s\n%s", marks, language, code, marks);
    free(marks);

    return text;
}

static char *add_paragraph(char *text, yyjson_val *part) {
    const char *value = yyjson_is_str(part) ? yyjson_get_str(part) : yyjson_get_str(yyjson_obj_get(part, "value"));
    const char *language = yyjson_get_str(yyjson_obj_get(part, "language"));
    char *code = language && value && *value ? fenced(language, value) : NULL;
    const char *more = code ? code : value;

    if (!more || !*more) {
        return text;
    }

    size_t length = text ? strlen(text) : 0;
    size_t size = length + strlen(more) + sizeof "\n\n";
    text = reallocate(text, size);
    snprintf(text + length, size - length, "%s%s", length ? "\n\n" : "", more);
    free(code);

    return text;
}

void read_description(Server *server, yyjson_val *result) {
    yyjson_val *contents = yyjson_obj_get(result, "contents");
    char *text = yyjson_is_arr(contents) ? NULL : add_paragraph(NULL, contents);
    yyjson_arr_iter parts = yyjson_arr_iter_with(contents);

    for (yyjson_val *part; (part = yyjson_arr_iter_next(&parts));) {
        text = add_paragraph(text, part);
    }

    bool plain = yyjson_equals_str(yyjson_obj_get(contents, "kind"), "plaintext");
    server->describe_request = 0;
    server->described(text, !plain);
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

bool server_describe(Server *server, const char *path, size_t offset, void (*answered)(const char *text, bool markdown)) {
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
