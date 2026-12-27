#pragma once

#include "database.h"
#include "download.h"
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

typedef struct {
    int request; // 0 if no answer is expected.
    DefinitionAnswer answered;
} DefinitionQuestion;

typedef struct {
    Reference *places;
    size_t count;
} ReferenceList;
typedef struct {
    char *path;
    const Language *language;
    FileStamp stamp;
    bool outdated; // Its headers may be in other places since.
} ReadFile;
typedef struct {
    int private_request;
    bool private;
    int requests[2]; // 0 if no answer is expected.
    ReferenceList found[2];
    Document *files; // Open only until the answer comes.
    size_t file_count;
    FileStamp *stamps; // Of the files.
    size_t unread;
    size_t offset;
    ReferenceAnswer answered;
} ReferenceQuestion;

typedef struct Borrowing Borrowing;
typedef struct {
    char *path;
    CompileCommand command; // The last one that it got.
} Borrower;

struct Server {
    const Language *language;
    char *root;
    bool in_project;
    bool knows_headers;
    char **headers; // The options that say where they are.
    size_t header_count;
    Document edited;

    Borrowing *borrowing; // NULL if no header waits for a command.
    Borrower *borrowers;
    size_t borrower_count;
    char *plain; // A compile_commands.json without both C and Objective-C, or NULL.
    FileStamp plain_stamp;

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

    bool pulls; // It only tells problems when it is asked.
    int pull_request; // 0 if no answer is expected.
    int pulled_version;
    int pull_tries;
    bool pull_again;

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
    bool finds_uses;
    bool finds_references;
    int describe_request;
    DefinitionQuestion define;
    DefinitionQuestion link;
    ReferenceQuestion references;
    ReadFile *read; // What the server knows although it is closed.
    size_t read_count;
    ReadFile *ahead; // What it reads before anybody asks.
    size_t ahead_count;
    bool reads_ahead;
    int ahead_request; // 0 if no answer is expected.
    bool ahead_begun;
    int uses_request;
    bool uses_waiting; // Until the server is ready.
    size_t uses_offset;
    void (*described)(const char *text, bool markdown);
    void (*found_uses)(const Use *uses, size_t count);
};

void start_program(Server *server);
void send_initialize(Server *server);
PlatformProcess *start_command(const Language *language, const ServerCommand *command, const char *folder,
                               void (*output)(void *context, const char *bytes, size_t length),
                               void (*stopped)(void *context), void *context);
