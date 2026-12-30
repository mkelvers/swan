#include "questions.h"

#include "editor/text/allocate.h"
#include "paths.h"
#include "problems.h"
#include "protocol.h"
#include "references.h"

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

bool led_to(const Server *server, const char *path) {
    for (size_t i = 0; i < server->led_count; i++) {
        if (strcmp(server->led[i], path) == 0) {
            return true;
        }
    }

    return false;
}

static void remember_led(Server *server, const char *path) {
    if (path && !led_to(server, path)) {
        server->led = reallocate(server->led, (server->led_count + 1) * sizeof *server->led);
        server->led[server->led_count++] = duplicate(path);
    }
}

void read_definition(Server *server, DefinitionQuestion *question, yyjson_val *result) {
    yyjson_val *place = yyjson_is_arr(result) ? yyjson_arr_get_first(result) : result;
    yyjson_val *range = yyjson_obj_get(place, "range");
    char *path = path_in(yyjson_get_str(yyjson_obj_get(place, "uri")));
    question->request = 0;
    remember_led(server, path);
    question->answered(path, position_in(yyjson_obj_get(range, "start")), position_in(yyjson_obj_get(range, "end")));
    free(path);
}

void read_uses(Server *server, yyjson_val *result) {
    size_t range_count;
    RangedItem *ranges = read_ranges(result, &range_count);
    Use *uses = allocate(range_count * sizeof *uses);
    size_t count = 0;

    for (size_t i = 0; i < range_count; i++) {
        Use use = {position_offset(server->edited.text, ranges[i].start),
                   position_offset(server->edited.text, ranges[i].end)};

        if (use.start < use.end) {
            uses[count++] = use;
        }
    }

    server->uses_request = 0;
    server->found_uses(uses, count);
    free(ranges);
    free(uses);
}

void server_forget_definition(Server *server) {
    if (server) {
        server->define.request = 0;
        forget_references(server);
    }
}

bool server_is_defining(const Server *server) {
    return server && (server->define.request || server->search.going || waits_for_references(server));
}

void forget_answers(Server *server) {
    server->describe_request = 0;
    server->define.request = 0;
    server->link.request = 0;
    server->uses_request = 0;
    server->uses_waiting = false;
}

static int ask_about(Server *server, const Document *about, const char *method, size_t offset) {
    yyjson_mut_val *parameters;
    yyjson_mut_val *document;
    yyjson_mut_doc *message = new_document_call(about, method, &parameters, &document);
    add_position(message, parameters, "position", about->text, offset);

    return send_request(server, message);
}

bool server_describe(Server *server, const char *path, size_t offset, void (*answered)(const char *text, bool markdown)) {
    const Document *document = find_document(server, path);

    if (!document || !server->ready || !server->describes) {
        return false;
    }

    server->described = answered;
    server->describe_request = ask_about(server, document, "textDocument/hover", offset);

    return true;
}

static bool ask_definition(Server *server, DefinitionQuestion *question, const char *path, size_t offset,
                           DefinitionAnswer answered) {
    const Document *document = find_document(server, path);

    if (!document || !server->ready || !server->defines) {
        return false;
    }

    question->answered = answered;
    question->request = ask_about(server, document, "textDocument/definition", offset);

    return true;
}

bool server_define(Server *server, const char *path, size_t offset, DefinitionAnswer answered) {
    return server && ask_definition(server, &server->define, path, offset, answered);
}

bool server_find_link(Server *server, const char *path, size_t offset, DefinitionAnswer answered) {
    return server && ask_definition(server, &server->link, path, offset, answered);
}

void ask_waiting(Server *server) {
    if (server->uses_waiting && server->finds_uses) {
        server->uses_request = ask_about(server, &server->edited, "textDocument/documentHighlight", server->uses_offset);
    }

    server->uses_waiting = false;
}

bool server_find_uses(Server *server, const char *path, size_t offset,
                      void (*answered)(const Use *uses, size_t count)) {
    if (!find_document(server, path) || !server->process || (server->ready && !server->finds_uses)) {
        return false;
    }

    server->found_uses = answered;
    server->uses_offset = offset;
    server->uses_waiting = true;

    if (server->ready) {
        ask_waiting(server);
    }

    return true;
}
