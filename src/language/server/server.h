#pragma once

#include "editor/text/buffer.h"
#include "positions.h"
#include "suggestions.h"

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
// Takes the server of the previous file, and keeps its program running if this file needs the same one. A file that is
// in no project, such as a header of the system, joins the project that is open.
// Returns NULL if the file's language has none.
Server *server_open(Server *previous, const char *path, const Buffer *text);
// Closes its files and keeps the program running, for a file that has no server. Until server_open, it can only help
// with a file that server_show opens.
void server_rest(Server *server);
bool server_exists(const char *path, const Buffer *text);
// Whether server_open would keep this server for the file. False without a server.
bool server_fits(const Server *server, const char *path, const Buffer *text);
void server_update(Server *server, const Buffer *text);
// Opens a second file, which is only read, in place of the last one. A NULL path closes it, and so does server_open
// when it goes to another file.
void server_show(Server *server, const char *path, const Buffer *text);
// Whether it has a second file open. False without a server.
bool server_shows(const Server *server);
// In the order of the text. They move along with it until the server has looked again.
const Problem *server_problems(Server *server, const char *path, size_t *count);
// Asks what could be typed at the offset. The last suggestions stay until the answer comes. The trigger is the
// character that was just typed if server_triggers says so, or 0. Returns false if the server can't help.
bool server_suggest(Server *server, size_t offset, char trigger, void (*answered)(void));
bool server_triggers(const Server *server, char typed);
// Incomplete means that asking again after more typing can give others.
const Suggestion *server_suggestions(const Server *server, size_t *count, bool *incomplete);
// Where an edit of a suggestion goes now, after more was typed at the cursor.
TextEdit server_edit_now(const Server *server, TextEdit edit);
void server_forget_suggestions(Server *server);
// Both return false if the server can't help. An edit makes them forget the question, and the answer never comes.
// The text is NULL if there is nothing to say, and so is the path if there is no definition.
bool server_describe(Server *server, const char *path, size_t offset,
                     void (*answered)(const char *text, bool markdown));
bool server_define(Server *server, const char *path, size_t offset,
                   void (*answered)(const char *path, Position position));
void server_saved(Server *server);
void server_close(Server *server);
