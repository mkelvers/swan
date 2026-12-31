#pragma once

#include "connection.h"

// NULL if the server doesn't know the file. Valid until a file is added or forgotten.
const ReadFile *find_read(const Server *server, const char *path);
// Takes the path.
void add_read(Server *server, ReadFile file);
void forget_read(Server *server, const char *path);
void forget_all_read(Server *server);
// Call it when nobody can tell any more which text of the file the server has, such as when it is opened for editing or
// when reading it was stopped. If a use in it is found, a search has it read again, unless that was tried with the
// same stamp.
void doubt_read(Server *server, const char *path, FileStamp tried);
// Call it whenever the server gets the text of a file, because a link can lead somewhere else by then.
void remember_link(Server *server, const char *path);
// Does nothing if the server doesn't know the file. During a search, call read_changed instead, which also has the file
// read again.
void outdate_read(Server *server, const char *path);
// The next question about references has every file read again that has the name in it.
void read_again(Server *server);
bool has_stamp(FileStamp stamp);
bool same_stamps(FileStamp a, FileStamp b);
