#pragma once

#include "documents/document.h"
#include "language/syntax/languages.h"

// The files that belong together, for when nothing tells the language server which ones do.
typedef struct {
    char *path;
    LoadedFile file;
    const Language *language;
} ProjectFile;
// Finds the files that have the name in them, in the background. The one before is forgotten, and so never answered.
void search_project(const char *name, void (*found)(const ProjectFile *files, size_t count));
void forget_project_search(void);
// Tells the server of the current file where the project keeps its headers, now or once they are found. Also finds out
// which of them are Objective-C if that matters for what shows, and calls headers_known.
void share_project(void);
// Something directly in a folder of the workspace has changed, or anything anywhere if it is NULL.
void project_changed(const char *folder);
void stop_project(void);
