#pragma once

#include "documents/listing.h"
#include "server/server.h"

// Lists the places where a name is used, in the background. They are in the order of server_find_references, and those
// that declare the name are left out. The path is that of the file that the server was asked from, and only for that one
// does it know a text that isn't saved. Ready takes the list. It is never called if the list was forgotten in the
// meantime.
void list_references(const char *name, const char *path, const Buffer *text, const Reference *places, size_t count,
                     void (*ready)(Listing *list));
void forget_reference_list(void);
