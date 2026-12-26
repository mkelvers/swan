#pragma once

#include "language/syntax/languages.h"
#include "messages.h"
#include "platform/platform.h"
#include "server.h"

#include <yyjson.h>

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

    PlatformProcess *process; // NULL if it couldn't start or gave up.
    int starts;
    Inbox inbox;
    bool receiving;
    bool closed; // By what an answer led to, so receive has to free it.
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
    void (*described)(const char *text, bool markdown);
    void (*defined)(const char *path, Position position);
};

void start_program(Server *server);
