#pragma once

#include "connection.h"

// Lets go of the edited file, which stays open for as long as the search from it goes on. Returns false without a
// search.
bool rest_search(Server *server);
// The file of the question, which may not be the edited one anymore.
const Document *asked_about(const Server *server);
void end_search(Server *server);
// Call it when the server tells the problems of a file, which it only does once it has read it.
void file_was_read(Server *server, const char *path);
// `finished` means that the server has read every file that it was given for its index.
void index_moved(Server *server, bool finished);
// Call it only for a file that find_read knows, when it has changed or the server couldn't read it. A search doesn't
// end before the file is read again.
void read_changed(Server *server, const char *path, FileStamp stamp);
// Whether the server has yet to read the file as it is now by the name of its link.
bool read_by_link(Server *server, LinkedFile *linked, FileStamp stamp);
// Takes the list.
void answer_search(Server *server, ReferenceList list);
