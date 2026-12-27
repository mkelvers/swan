#pragma once

#include "server.h"

#include <yyjson.h>

// Does nothing if the answer is to another question.
void read_references(Server *server, int request, yyjson_val *result);
// The server tells what is wrong in a file once it has read it.
void file_was_read(Server *server, const char *path);
void forget_references(Server *server);
// The next question about references has every file read again that has the name in it.
void read_again(Server *server);
bool was_read(const Server *server, const char *path);
// All of them, or only the one with the path.
void forget_read(Server *server, const char *path);
