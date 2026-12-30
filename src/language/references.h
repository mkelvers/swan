#pragma once

#include "documents/listing.h"
#include "server/server.h"

// Lists the places where a name is used, in the background. They are in the order of server_find_references, and those
// that declare the name are left out. Ready takes the list. It is never called if the text changed, the keyboard went
// somewhere else, or the places were forgotten in the meantime.
void list_references(const char *name, const Reference *places, size_t count, void (*ready)(Listing *list));
// Call it when the user goes somewhere else.
void forget_reference_list(void);
