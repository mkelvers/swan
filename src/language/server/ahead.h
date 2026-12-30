#pragma once

#include "connection.h"

#include <yyjson.h>

void send_ahead(Server *server);
void add_ahead(Server *server, ReadFile file);
bool reads_ahead(const Server *server);
// Doesn't wait for the end. Which text the server has of these files is then unknown.
void stop_ahead(Server *server);
// Call it when the program is gone, or before the server gets other files.
void forget_ahead(Server *server);
// Call it once the server has answered that it has the files. It may even have read them by then.
void begin_ahead(Server *server);
// Also takes those of window/workDoneProgress/create.
void read_progress(Server *server, yyjson_val *parameters);
