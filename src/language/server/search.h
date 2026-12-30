#pragma once

#include "connection.h"

// Lets go of the edited file, which stays open for as long as the search from it goes on. Returns false without a search.
bool rest_search(Server *server);
// The file of the question, which may not be the edited one anymore.
const Document *asked_about(const Server *server);
void end_search(Server *server);
// The server tells what is wrong in a file once it has read it.
void file_was_read(Server *server, const char *path);
// The server is reading files that aren't open. Finished means that it has read all of them.
void index_moved(Server *server, bool finished);
// The places of a file are those of an older text. The search doesn't end before it is read again.
void read_changed(Server *server, const char *path, FileStamp stamp);
void answer_search(Server *server, ReferenceList list);
