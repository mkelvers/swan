#pragma once

#include "connection.h"

// Does nothing if the answer is to another question.
void read_references(Server *server, int request, yyjson_val *result);
void forget_references(Server *server);
