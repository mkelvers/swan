#pragma once

#include "editor/text/buffer.h"
#include "positions.h"
#include "suggestions.h"

typedef struct Server Server;
typedef struct {
    size_t start;
    size_t end;
} Use;
typedef struct {
    char *path;
    Position start;
    Position end;
    bool declaration; // Or the definition.
} Reference;
typedef void (*ReferenceAnswer)(const Reference *places, size_t count);
typedef void (*DefinitionAnswer)(const char *path, Position start, Position end);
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
// Closes its file and keeps the program running, for a file that has no server.
void server_rest(Server *server);
bool server_exists(const char *path, const Buffer *text);
// The name of a file that would tell the server which files belong together, or NULL if it has a project already. Without
// one, it may know only the open file.
const char *server_missing_project(const Server *server);
// Whether server_open would keep this server for the file. False without a server.
bool server_fits(const Server *server, const char *path, const Buffer *text);
void server_update(Server *server, const Buffer *text);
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
// All of these return false if the server can't help. An edit makes them forget the question, and the answer never comes.
// The text is NULL if there is nothing to say, and so is the path if there is no definition.
bool server_describe(Server *server, const char *path, size_t offset,
                     void (*answered)(const char *text, bool markdown));
bool server_define(Server *server, const char *path, size_t offset, DefinitionAnswer answered);
// The same question for a name that the mouse is only on. It doesn't replace the one of server_define.
bool server_find_link(Server *server, const char *path, size_t offset, DefinitionAnswer answered);
// Asks where the name at the offset is in the same file. A server that is still starting answers once it is ready.
bool server_find_uses(Server *server, const char *path, size_t offset,
                      void (*answered)(const Use *uses, size_t count));
// Asks where the name at the offset is in every file that the server knows. They come in the order of their paths, and of
// the text in each file.
bool server_find_references(Server *server, const char *path, size_t offset, ReferenceAnswer answered);
void server_saved(Server *server);
void server_close(Server *server);
