#pragma once

#include "suggestions.h"
#include "text/buffer.h"

typedef struct Server Server;
typedef enum {
    PROBLEM_ERROR = 1,
    PROBLEM_WARNING,
    PROBLEM_INFORMATION,
    PROBLEM_HINT,
} Severity;
typedef struct {
    size_t start;
    size_t end;
    Severity severity;
    char *message;
} Problem;
// Takes the server of the previous file, and keeps its program running if this file needs the same one.
// Returns NULL if the file's language has none.
Server *server_open(Server *previous, const char *path, const Buffer *text);
void server_update(Server *server, const Buffer *text);
// In the order of the text. They move along with it until the server has looked again.
const Problem *server_problems(const Server *server, size_t *count);
// Asks what could be typed at the offset. The last suggestions stay until the answer comes. The trigger is the
// character that was just typed if server_triggers says so, or 0. Returns false if the server can't help.
bool server_suggest(Server *server, size_t offset, char trigger, void (*answered)(void));
bool server_triggers(const Server *server, char typed);
// Incomplete means that asking again after more typing can give others.
const Suggestion *server_suggestions(const Server *server, size_t *count, bool *incomplete);
// Where an edit of a suggestion goes now, after more was typed at the cursor.
TextEdit server_edit_now(const Server *server, TextEdit edit);
void server_forget_suggestions(Server *server);
void server_saved(Server *server);
void server_close(Server *server);
