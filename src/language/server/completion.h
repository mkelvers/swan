#pragma once

#include "server.h"

#include <yyjson.h>

// Takes the message.
void read_suggestions(Server *server, yyjson_doc *message);
void clear_suggestions(Server *server);
void forget_question(Server *server);
