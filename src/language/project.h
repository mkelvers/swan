#pragma once

#include "server/server.h"

// The files that belong together, for when nothing tells the language server which ones do.
typedef struct {
    const ServerFile *files;
    size_t count;
    bool more; // Another part of the project is being searched.
    bool left_out; // A file with the name is too large for the server.
} FoundFiles;
// Finds the files that have the name in them, in the background. In a large project it answers more than once, each time
// with other files. The one before is forgotten, and so never answered.
void search_project(const char *name, void (*found)(FoundFiles found));
void forget_project_search(void);
// Tells the server of the current file where the project keeps its headers, now or once they are found.
void share_project(void);
void stop_project(void);
