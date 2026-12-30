#pragma once

#include "editor/text/buffer.h"
#include "platform/platform.h"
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
// In the order of their paths, and of the text in each file. Those in the same file share its path.
typedef struct {
    Reference *places;
    size_t count;
    char **paths;
    size_t path_count;
} ReferenceList;
void free_references(ReferenceList *list);
// Takes the list. Private means that no other file can use the name.
typedef void (*ReferenceAnswer)(ReferenceList list, bool private);
typedef struct {
    const char *path;
    FileStamp stamp;
} ServerFile;
typedef enum {
    SEARCH_GOES_ON, // All places come again in another answer, with those that are found until then.
    SEARCH_GAVE_UP, // The last answer, but the server never read some of the files.
    SEARCH_DONE,
} SearchState;
typedef struct {
    // Returns the text, which the server takes, or NULL if the file can't be read.
    char *(*load)(const char *path, size_t *length, FileStamp *stamp);
    // Takes the list.
    void (*answered)(ReferenceList list, SearchState state);
} ReferenceSearch;
typedef void (*DefinitionAnswer)(const char *path, Position start, Position end);
typedef enum {
    PROBLEM_ERROR = 1,
    PROBLEM_WARNING,
    PROBLEM_INFORMATION,
    PROBLEM_HINT,
} Severity;
enum { PROBLEM_TOLD = 1, PROBLEM_ASKED = 2 };
typedef struct {
    size_t start;
    size_t end;
    Severity severity;
    char *message;
    unsigned sources; // PROBLEM_TOLD if the server said it by itself, PROBLEM_ASKED if Swan asked, or both.
} Problem;
// Takes the server of the previous file, and keeps its program running if this file needs the same one. A file that is
// in no project, such as a header of the system, joins the project that is open.
// Returns NULL if the file's language has none.
Server *server_open(Server *previous, const char *path, const Buffer *text);
// Closes its file and keeps the program running, for a file that has no server.
void server_rest(Server *server);
bool server_exists(const char *path, const Buffer *text);
// Whether something tells the server which files belong together. If not, it knows only the open file.
bool server_has_project(const Server *server);
// C or Objective-C without a project: the server can't know where an #include counts from.
bool server_wants_headers(const Server *server);
// Takes options for a C compiler, such as -I/folder.
void server_use_headers(Server *server, const char *const *options, size_t count);
// Has clangd read these files before anybody asks about them, once for as long as it runs. It needs no texts.
void server_read_ahead(Server *server, const ServerFile *files, size_t count);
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
TextEdit server_edit_now(const Server *server, const Suggestion *suggestion, size_t index);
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
// Asks where the name at the offset is in every file that the server knows.
bool server_find_references(Server *server, const char *path, size_t offset, ReferenceAnswer answered);
// The same, after the server has read files that server_search_in gives it. The search goes on while the server rests,
// but ends without another answer when a file is opened, edited or asked about.
bool server_search_references(Server *server, const char *path, size_t offset, ReferenceSearch search);
// The server reads each file only once, until it changes. More means that others will follow. Returns false if the search
// has ended.
bool server_search_in(Server *server, const ServerFile *files, size_t count, bool more);
// Call it again and again while the search goes on. It answers with what is known by now, and gives up on files that the
// server hasn't read for a long time, as some never say that they have. Returns false if the search has ended.
bool server_hurry_search(Server *server);
// Whether an answer about a definition or its references is still to come.
bool server_is_defining(const Server *server);
bool server_is_searching(const Server *server);
// Forgets the questions of server_define and of the two that find references.
void server_forget_definition(Server *server);
void server_saved(Server *server);
void server_close(Server *server);
