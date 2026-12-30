#pragma once

#include "connection.h"

void read_problems(Server *server, yyjson_val *parameters);
// Does nothing unless the server has to be asked. While it still has a question, it is asked again after the answer.
void ask_problems(Server *server);
void read_pulled(Server *server, yyjson_val *message);
void forget_pull(Server *server);
void move_problems(Document *document, Change change);
void clear_problems(Document *document);
// Returns NULL if the server has no document with this path.
Document *find_document(Server *server, const char *path);
