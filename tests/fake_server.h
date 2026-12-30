#pragma once

#include "fake_platform.h"
#include "test.h"

#include <yyjson.h>

typedef struct {
    yyjson_doc *messages[1024];
    size_t count;
} Sent;

static inline Sent take_sent(void) {
    Sent sent = {0};
    size_t length;
    char *bytes = fake_program_read(&length);
    CHECK(bytes);

    for (size_t i = 0; i < length;) {
        size_t size;
        int header;
        CHECK(sscanf(bytes + i, "Content-Length: %zu %n", &size, &header) == 1);
        i += (size_t)header;
        CHECK(i + size <= length && sent.count < sizeof sent.messages / sizeof *sent.messages);
        yyjson_doc *message = yyjson_read(bytes + i, size, 0);
        CHECK(message);
        sent.messages[sent.count++] = message;
        i += size;
    }

    free(bytes);

    return sent;
}

static inline void free_sent(Sent *sent) {
    for (size_t i = 0; i < sent->count; i++) {
        yyjson_doc_free(sent->messages[i]);
    }

    sent->count = 0;
}

static inline yyjson_val *sent_at(const Sent *sent, size_t index) {
    CHECK(index < sent->count);

    return yyjson_doc_get_root(sent->messages[index]);
}

static inline bool is_call(yyjson_val *message, const char *method) {
    return yyjson_equals_str(yyjson_obj_get(message, "method"), method);
}

static inline void say(const char *body) {
    char header[64];
    int size = snprintf(header, sizeof header, "Content-Length: %zu\r\n\r\n", strlen(body));
    CHECK(fake_program_write(header, (size_t)size));
    fake_program_write(body, strlen(body));
}

static inline int request_id(yyjson_val *message) {
    CHECK(yyjson_is_int(yyjson_obj_get(message, "id")));

    return yyjson_get_int(yyjson_obj_get(message, "id"));
}

// Answers the request to start, and takes what Swan says before and after.
static inline void begin_server(const char *abilities) {
    Sent sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "initialize"));
    char answer[4096];
    snprintf(answer, sizeof answer, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"capabilities\":%s}}",
             request_id(sent_at(&sent, 0)), abilities);
    free_sent(&sent);
    say(answer);
}

typedef struct {
    int line;
    int start;
    int end;
    int severity;
    const char *message;
} SaidProblem;

// The last one has no message.
static inline void say_problems(const char *uri, int version, const SaidProblem *problems) {
    char message[4096];
    int length = snprintf(message, sizeof message,
                          "{\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"%s\",\"version\":%d,"
                          "\"diagnostics\":[{\"message\":\"It has no place.\"}",
                          uri, version);

    for (; problems->message; problems++) {
        length += snprintf(message + length, sizeof message - (size_t)length,
                           ",{\"range\":{\"start\":{\"line\":%d,\"character\":%d},\"end\":{\"line\":%d,"
                           "\"character\":%d}},\"severity\":%d,\"message\":\"%s\"}",
                           problems->line, problems->start, problems->line, problems->end, problems->severity,
                           problems->message);
    }

    snprintf(message + length, sizeof message - (size_t)length, "]}}");
    say(message);
}

// Answers the last question of a kind. Returns false if there was none.
static inline bool say_result(const char *method, const char *result) {
    Sent sent = take_sent();
    int request = 0;

    for (size_t i = 0; i < sent.count; i++) {
        request = is_call(sent_at(&sent, i), method) ? request_id(sent_at(&sent, i)) : request;
    }

    free_sent(&sent);

    if (request) {
        size_t size = strlen(result) + 100;
        char *answer = malloc(size);
        snprintf(answer, size, "{\"id\":%d,\"result\":%s}", request, result);
        say(answer);
        free(answer);
    }

    return request;
}

typedef struct {
    const char *path;
    int line;
    int start;
    int end;
} SaidPlace;

enum { PLACES_LIMIT = 4096 };

// The last one has no path. It begins with what isn't a place in a file, which Swan has to leave out.
static inline const char *list_places(char text[PLACES_LIMIT], const SaidPlace *places) {
    size_t length = (size_t)snprintf(text, PLACES_LIMIT, "[{\"uri\":\"jar:x\"},7");

    for (; places->path; places++) {
        length += (size_t)snprintf(text + length, PLACES_LIMIT - length,
                                   ",{\"uri\":\"file://%s\",\"range\":{\"start\":{\"line\":%d,\"character\":%d},"
                                   "\"end\":{\"line\":%d,\"character\":%d}}}",
                                   places->path, places->line, places->start, places->line, places->end);
    }

    snprintf(text + length, PLACES_LIMIT - length, "]");

    return text;
}

// Answers the last two questions about references: first the one with declarations, or first the one without.
static inline bool say_references(const char *all, const char *uses, bool uses_first) {
    Sent sent = take_sent();
    int ids[2] = {0};

    for (size_t i = 0; i < sent.count; i++) {
        yyjson_val *message = sent_at(&sent, i);

        if (is_call(message, "textDocument/references")) {
            yyjson_val *context = yyjson_obj_get(yyjson_obj_get(message, "params"), "context");
            ids[!yyjson_get_bool(yyjson_obj_get(context, "includeDeclaration"))] = request_id(message);
        }
    }

    free_sent(&sent);

    for (int i = 0; i < 2 && ids[0] && ids[1]; i++) {
        int which = uses_first ? !i : i;
        const char *result = which ? uses : all;
        size_t size = strlen(result) + 100;
        char *answer = malloc(size);
        snprintf(answer, size, "{\"id\":%d,\"result\":%s}", ids[which], result);
        say(answer);
        free(answer);
    }

    fake_finish_begun();

    return ids[0] && ids[1];
}

static inline bool say_suggestions(const char *items) {
    return say_result("textDocument/completion", items);
}
