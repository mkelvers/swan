#pragma once

#include "documents/listing.h"
#include "server/server.h"

// Works in the background. Takes the places, and leaves out those that declare the name. `text` is that of `path`, with
// its unsaved changes. `ready` takes the list, and is never called after forget_reference_list.
void list_references(const char *name, const char *path, const Buffer *text, ReferenceList places,
                     void (*ready)(Listing *list));
void forget_reference_list(void);
bool is_listing_references(void);
