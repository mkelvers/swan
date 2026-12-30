#pragma once

#include "server/server.h"

typedef struct {
    const ServerFile *files;
    size_t count;
    bool more;
    bool left_out;
} FoundFiles;
// Works in the background. In a large project it answers more than once, each time with other files. A new search ends
// the one before without an answer.
void search_project(const char *name, void (*found)(FoundFiles found));
void forget_project_search(void);
// Tells the server of the current file where the headers are, possibly only once they are found.
void share_project(void);
void stop_project(void);
