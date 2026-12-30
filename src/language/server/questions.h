#pragma once

#include "connection.h"

void read_description(Server *server, yyjson_val *result);
void read_definition(Server *server, DefinitionQuestion *question, yyjson_val *result);
// Whether a definition that this server found is in the file.
bool led_to(const Server *server, const char *path);
void read_uses(Server *server, yyjson_val *result);
// Call it once the server is ready.
void ask_waiting(Server *server);
// Not those about references, problems or suggestions.
void forget_answers(Server *server);
