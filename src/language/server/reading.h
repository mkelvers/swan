#pragma once

#include "connection.h"

// NULL if the server doesn't know the file. Valid until a file is added or forgotten.
const ReadFile *find_read(const Server *server, const char *path);
// Takes the path.
void add_read(Server *server, ReadFile file);
void forget_read(Server *server, const char *path);
void forget_all_read(Server *server);
// Call it after an edit or a stop in the middle, when nobody can tell which text of the file the server has.
void doubt_read(Server *server, const char *path);
// Call it when the file has changed. The server then has to read it again.
void outdate_read(Server *server, const char *path);
// The next question about references has every file read again that has the name in it.
void read_again(Server *server);
bool has_stamp(FileStamp stamp);
bool same_stamps(FileStamp a, FileStamp b);
