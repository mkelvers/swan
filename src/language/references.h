#pragma once

#include "server/server.h"

// Lists the places where a name is used, in the tab for the name. They are in the order of server_find_references, and
// those that declare the name are left out.
void show_references(const char *name, const Reference *places, size_t count);
