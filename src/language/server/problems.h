#pragma once

#include "connection.h"

void read_problems(Server *server, yyjson_val *parameters);
// For a server that only tells them when it is asked. Asks once more after the answer if it is still busy.
void ask_problems(Server *server);
void read_pulled(Server *server, yyjson_val *message);
void forget_pull(Server *server);
// Keeps them with the text that they are about while it changes.
void move_problems(Document *document, Change change);
void clear_problems(Document *document);
// Returns NULL if the server has no document with this path.
Document *find_document(Server *server, const char *path);
