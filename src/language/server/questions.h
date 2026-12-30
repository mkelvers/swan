#pragma once

#include "connection.h"

void read_description(Server *server, yyjson_val *result);
void read_definition(Server *server, DefinitionQuestion *question, yyjson_val *result);
// Whether a definition that this server found is in the file.
bool led_to(const Server *server, const char *path);
void read_uses(Server *server, yyjson_val *result);
// What was asked before the server was ready.
void ask_waiting(Server *server);
// Of every question here.
void forget_answers(Server *server);
