#pragma once

#include "connection.h"

void read_problems(Server *server, yyjson_val *parameters);
// Keeps them with the text that they are about while it changes.
void move_problems(Document *document, Change change);
void clear_problems(Document *document);
// Returns NULL if the server has no document with this path.
Document *find_document(Server *server, const char *path);
