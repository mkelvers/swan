#pragma once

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
void server_saved(Server *server);
void server_close(Server *server);
