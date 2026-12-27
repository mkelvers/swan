#pragma once

#include "server.h"

#include <yyjson.h>

// Both do nothing if there is nothing to read.
void send_ahead(Server *server);
void read_progress(Server *server, yyjson_val *parameters);
