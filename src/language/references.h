#pragma once

#include "documents/listing.h"
#include "server/server.h"

// Lists the places where a name is used, in the background. It takes them, and leaves out those that declare the name. The
// path is that of the file that the server was asked from, and only for that one does it know a text that isn't saved.
// Ready takes the list. It is never called if the list was forgotten in the meantime.
void list_references(const char *name, const char *path, const Buffer *text, ReferenceList places,
                     void (*ready)(Listing *list));
void forget_reference_list(void);
bool is_listing_references(void);
