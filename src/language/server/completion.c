#include "completion.h"

#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "protocol.h"

#include <string.h>

void clear_suggestions(Server *server) {
    for (size_t i = 0; i < server->suggestion_count; i++) {
        free(server->suggestions[i].edits);
    }

    free(server->suggestions);
    server->suggestions = NULL;
    server->suggestion_count = 0;
    yyjson_doc_free(server->suggest_answer);
    server->suggest_answer = NULL;
}

void forget_question(Server *server) {
    if (server->suggest_request) {
        buffer_free(server->suggest_text);
        server->suggest_request = 0;
    }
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

void read_suggestions(Server *server, yyjson_doc *message) {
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

static void cancel_question(Server *server) {
    if (server->suggest_request) {
        yyjson_mut_val *parameters;
        yyjson_mut_doc *message = new_call("$/cancelRequest", &parameters);
        yyjson_mut_obj_add_int(message, parameters, "id", server->suggest_request);
        send_message(server, message);
    }

    forget_question(server);
}

bool server_triggers(const Server *server, char typed) {
    return server && server->edited.path && server->ready && typed && strchr(server->triggers, typed);
}

TextEdit server_edit_now(const Server *server, TextEdit edit) {
    size_t length = buffer_length(server->edited.text);
    size_t head = server->answer_offset + length - server->answer_length;
    edit.start = edit.start >= server->answer_offset ? edit.start + length - server->answer_length : edit.start;
    edit.end = edit.end >= server->answer_offset ? edit.end + length - server->answer_length : edit.end;
    edit.start = edit.start > head && edit.end <= head ? head : edit.start;

    return edit;
}

void server_forget_suggestions(Server *server) {
    if (server) {
        cancel_question(server);
        clear_suggestions(server);
    }
}

bool server_suggest(Server *server, size_t offset, char trigger, void (*answered)(void)) {
    if (!server || !server->edited.path || !server->ready || !server->suggests) {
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

const Suggestion *server_suggestions(const Server *server, size_t *count, bool *incomplete) {
    *count = server ? server->suggestion_count : 0;
    *incomplete = server && server->suggestions_incomplete;

    return server ? server->suggestions : NULL;
}
