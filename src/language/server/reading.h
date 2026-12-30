#pragma once

#include "connection.h"

// What the server has read, for as long as it runs. NULL if it doesn't know the file.
const ReadFile *find_read(const Server *server, const char *path);
// Takes the path. What was known of the file before is forgotten.
void add_read(Server *server, ReadFile file);
void forget_read(Server *server, const char *path);
void forget_all_read(Server *server);
// After an edit or a stop in the middle, nobody can tell which text of the file the server has.
void doubt_read(Server *server, const char *path);
// Its places are those of an older text, so it has to be read again.
void outdate_read(Server *server, const char *path);
// The next question about references has every file read again that has the name in it.
void read_again(Server *server);
bool has_stamp(FileStamp stamp);
bool same_stamps(FileStamp a, FileStamp b);
