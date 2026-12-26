#pragma once

#include "connection.h"

void read_description(Server *server, yyjson_val *result);
void read_definition(DefinitionQuestion *question, yyjson_val *result);
void read_uses(Server *server, yyjson_val *result);
// What was asked before the server was ready.
void ask_waiting(Server *server);
// Of every question here.
void forget_answers(Server *server);
