#pragma once

#include "connection.h"

// Takes the message.
void read_suggestions(Server *server, yyjson_doc *message);
void clear_suggestions(Server *server);
void forget_question(Server *server);
