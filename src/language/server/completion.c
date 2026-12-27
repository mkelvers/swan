#include "completion.h"

#include "connection.h"
#include "editor/text/allocate.h"
#include "editor/text/walk.h"
#include "protocol.h"

#include <stdlib.h>
#include <string.h>

void clear_suggestions(Server *server) {
    for (size_t i = 0; i < server->suggestion_count; i++) {
        free(server->suggestions[i].edits);
        free(server->suggestions[i].plain);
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

static bool is_digit(char letter) {
    return letter >= '0' && letter <= '9';
}

#define NAME_LETTERS "0123456789_ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"

// Swan doesn't move through the places that a snippet leaves open. It keeps the text that they show at first, and selects
// the first place.
static char *without_snippets(const char *text, size_t *start, size_t *end) {
    char *plain = allocate(strlen(text) + 1);
    size_t length = 0;
    size_t open = 0;
    size_t selected = 0; // How deep the place is that will be selected, while it is open.
    size_t first = SIZE_MAX;
    *start = SIZE_MAX;

    while (*text) {
        if (*text == '\\' && text[1] && strchr("\\$}", text[1])) {
            plain[length++] = text[1];
            text += 2;
        } else if (*text == '}' && open > 0) {
            if (open == selected) {
                *end = length;
                selected = 0;
            }

            open--;
            text++;
        } else if (*text == '$' && (text[1] == '{' || is_digit(text[1]))) {
            bool braces = text[1] == '{';
            text += braces ? 2 : 1;
            // The one with the number 0 comes last.
            size_t number = is_digit(*text) ? (size_t)strtoul(text, NULL, 10) - 1 : SIZE_MAX;
            bool best = is_digit(*text) && (number < first || *start == SIZE_MAX);
            text += strspn(text, braces ? NAME_LETTERS : "0123456789");
            open += braces;

            if (best) {
                first = number;
                *start = length;
                *end = length;
                selected = braces ? open : 0;
            }

            if (braces && *text == '|') {
                // The first choice stands for all of them.
                size_t choice = strcspn(++text, ",|");
                memcpy(plain + length, text, choice);
                length += choice;
                text += strcspn(text, "}");
            } else if (braces && *text == ':') {
                text++;
            }
        } else {
            plain[length++] = *text++;
        }
    }

    plain[length] = 0;

    if (*start == SIZE_MAX) {
        *start = length;
        *end = length;
    }

    return plain;
}

// A word ends at a -, but a name such as align-content doesn't. What was typed of it before the word has to be the same,
// and only the rest is still to be compared.
static const char *rest_of_name(const Buffer *text, size_t start, size_t start_of_word, const char *filter) {
    char typed[64];
    size_t length = start < start_of_word ? start_of_word - start : 0;

    if (length == 0 || length > sizeof typed || buffer_read(text, start, length, typed) != length) {
        return filter;
    }

    for (size_t i = 0; i < length; i++) {
        if (typed[i] != '-' && !strchr(NAME_LETTERS, typed[i])) {
            return filter;
        }
    }

    return strncmp(filter, typed, length) == 0 ? filter + length : NULL;
}

static bool is_edit(const Buffer *text, TextEdit edit) {
    return edit.text && edit.start <= edit.end && edit.end <= buffer_length(text);
}

static bool read_suggestion(const Server *server, yyjson_val *item, size_t start_of_word, Suggestion *suggestion) {
    enum { SNIPPET = 2 };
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

    filter = rest_of_name(text, main.start, start_of_word, filter ? filter : label);

    if (!filter) {
        return false;
    }

    *suggestion = (Suggestion){.label = label + strspn(label, " "),
                               .detail = yyjson_get_str(yyjson_obj_get(item, "detail")),
                               .filter = filter,
                               .order = order ? order : label,
                               .kind = kind_of(yyjson_get_int(yyjson_obj_get(item, "kind"))),
                               .edits = allocate((yyjson_arr_size(others) + 1) * sizeof(TextEdit)),
                               .edit_count = 1,
                               .select_start = strlen(main.text),
                               .select_end = strlen(main.text)};

    if (yyjson_get_int(yyjson_obj_get(item, "insertTextFormat")) == SNIPPET) {
        suggestion->plain = without_snippets(main.text, &suggestion->select_start, &suggestion->select_end);
        main.text = suggestion->plain;
    }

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

// A place at the cursor can stay before what was typed since, or move after it.
static size_t place_now(const Server *server, size_t place, bool after) {
    size_t length = buffer_length(server->edited.text);
    size_t head = server->answer_offset + length - server->answer_length;

    if (place > server->answer_offset || (place == server->answer_offset && after)) {
        return place + length - server->answer_length;
    }

    return place < head ? place : head;
}

TextEdit server_edit_now(const Server *server, const Suggestion *suggestion, size_t index) {
    TextEdit edit = suggestion->edits[index];
    bool main = index == 0;
    // Only the edit at the cursor replaces what was typed. Another one can end or begin there.
    bool after = main || edit.start >= server->answer_offset;

    return (TextEdit){place_now(server, edit.start, !main), place_now(server, edit.end, after), edit.text};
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
