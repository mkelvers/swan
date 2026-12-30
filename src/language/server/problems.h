#pragma once

#include "connection.h"

// These two return true if they keep the message.
bool read_problems(Server *server, yyjson_doc *message);
void ask_problems(Server *server);
bool read_pulled(Server *server, yyjson_doc *answer);
void forget_pull(Server *server);
void move_problems(Document *document, Change change);
void clear_problems(Document *document);
Document *find_document(Server *server, const char *path);
