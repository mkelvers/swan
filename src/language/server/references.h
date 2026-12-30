#pragma once

#include "connection.h"

#include <yyjson.h>

// Forgets the question before. Returns false if the server can't help.
bool begin_references(Server *server, const char *path, size_t offset);
// About the offset that the question began with. The document has to be open.
void ask_references(Server *server, const Document *about);
bool waits_for_references(const Server *server);
// Returns true if it keeps the message. An answer to another question does nothing.
bool read_references(Server *server, int request, yyjson_doc *message);
// Also ends the search.
void forget_references(Server *server);
