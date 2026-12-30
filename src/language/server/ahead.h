#pragma once

#include "connection.h"

#include <yyjson.h>

// Both do nothing if there is nothing to read.
void send_ahead(Server *server);
void add_ahead(Server *server, ReadFile file);
bool reads_ahead(const Server *server);
// Without waiting for the end.
void stop_ahead(Server *server);
// The program is gone, and with it what it was reading.
void forget_ahead(Server *server);
// The server has the files now, and may even have read them.
void begin_ahead(Server *server);
// Also of the request that comes before the progress.
void read_progress(Server *server, yyjson_val *parameters);
