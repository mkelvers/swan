#pragma once

#include "connection.h"

#include <yyjson.h>

// Both do nothing if there is nothing to read.
void send_ahead(Server *server);
void add_ahead(Server *server, ReadFile file);
bool reads_ahead(const Server *server);
// Without waiting for the end.
void stop_ahead(Server *server);
void read_progress(Server *server, yyjson_val *parameters);
