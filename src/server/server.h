#pragma once

#include "text/buffer.h"

typedef struct Server Server;
// Takes the server of the previous file, and keeps its program running if this file needs the same one.
// Returns NULL if the file's language has none.
Server *server_open(Server *previous, const char *path, const Buffer *text);
void server_update(Server *server, const Buffer *text);
void server_saved(Server *server);
void server_close(Server *server);
