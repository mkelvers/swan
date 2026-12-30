#pragma once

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

typedef struct ProblemsJob ProblemsJob; // Problems that are too many to place on the main thread.
typedef struct {
    const Language *language;
    char *path; // NULL if none is open.
    char *uri;
    Buffer *text;
    int version;
    Problem *problems;
    size_t problem_count;
    ProblemsJob *problem_jobs[2]; // For what it told and what it was asked. NULL if none is running.
} Document;

typedef struct {
    int request; // 0 if no answer is expected.
    DefinitionAnswer answered;
} DefinitionQuestion;

typedef struct ReadingJob ReadingJob; // A message that is too large to read on the main thread.
typedef struct PlacesJob PlacesJob;
typedef struct CheckJob CheckJob;
typedef struct LoadJob LoadJob;
typedef struct {
    char *path;
    FileStamp stamp; // Zero if nobody knows which text the server has.
    bool outdated;   // Its headers may be in other places since.
} ReadFile;
typedef struct {
    int private_request;
    bool private;
    int requests[2]; // 0 if no answer is expected.
    yyjson_doc *answers[2]; // Until both are there.
    PlacesJob *job;         // Reads them. NULL if it isn't running.
    size_t offset;
    ReferenceAnswer answered;
} ReferenceQuestion;
typedef struct {
    Document document;
    FileStamp stamp;
} OpenFile;
typedef struct {
    bool going; // The question is asked again until every file has been read.
    ReferenceSearch by;
    Document about;  // The file that was asked about, once it isn't the edited one any more. Open until the end.
    ReadFile *files; // Still to be read, from the next one on.
    size_t file_count;
    size_t file_capacity;
    size_t next;
    bool more;      // Others will follow.
    OpenFile *open; // The server is reading these.
    size_t open_count;
    LoadJob *loading; // The text of one of them, which the server gets then. NULL if it isn't running.
    bool indexing; // And those that are read ahead.
    double moved;  // When it last read something.
    bool news;     // Since the last question.
    bool hurried;
    bool gave_up;  // On some of the files.
    bool complete; // Everything was read when it was asked.
} Search;

typedef enum {
    INDEX_SILENT, // It can be off.
    INDEX_BUSY,
    INDEX_IDLE,
} IndexState;

struct Server {
    const Language *language;
    char *root;
    bool in_project;
    char *lone_file; // The one that it was started for, if that is in no project.
    bool knows_headers;
    char **headers; // The options that say where they are.
    size_t header_count;
    char **led; // The files that its definitions led to.
    size_t led_count;
    Document edited;

    PlatformProcess *process; // NULL if it couldn't start or gave up.
    int starts;
    Inbox inbox;
    ReadingJob *reading; // What came after its message has to wait. NULL if it isn't running.
    bool receiving;
    bool closed; // By what an answer led to, so receive has to free it.
    bool ready;
    Sync sync;
    bool wants_saves;
    int last_request;
    int initialize_request;

    bool pulls; // It tells some of its problems only when it is asked.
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
    Search search;
    ReadFile *read; // What the server knows although it is closed, in the order of the paths.
    size_t read_count;
    ReadFile *ahead; // What it reads for its index, without opening it.
    size_t ahead_count;
    bool reads_ahead;
    int ahead_request; // 0 if no answer is expected.
    bool ahead_begun;
    CheckJob *checking; // Whether it could read them. NULL if it isn't running.
    IndexState index;
    bool index_fails;
    int uses_request;
    bool uses_waiting; // Until the server is ready.
    size_t uses_offset;
    void (*described)(const char *text, bool markdown);
    void (*found_uses)(const Use *uses, size_t count);
};

void start_program(Server *server);
void forget_inbox(Server *server);
// The command is the one that started it.
void send_initialize(Server *server, const ServerCommand *command);
PlatformProcess *start_command(const Language *language, const ServerCommand *command, const char *folder,
                               void (*output)(void *context, const char *bytes, size_t length),
                               void (*stopped)(void *context), void *context);
