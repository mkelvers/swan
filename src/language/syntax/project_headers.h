#pragma once

#include "headers.h"
#include "platform/platform.h"

// Which headers of a project need Objective-C. Only what makes it writes to it, so any thread can read it afterwards.
typedef struct ProjectHeaders ProjectHeaders;
typedef enum {
    HEADER_UNKNOWN, // Not in the project.
    HEADER_C,
    HEADER_OBJC,
} HeaderAnswer;
// The paths are in the order of the names of the files. Without deep, it has only what is directly in the folder.
ProjectHeaders *project_headers_new(const char *folder, bool deep, char *const *paths, size_t count);
// Give it each file that it may answer about. It leaves out those that aren't headers.
void project_headers_add(ProjectHeaders *project, const char *path, FileStamp stamp, const char *text, size_t length);
// Call it after the last one, in the background. It reads the frameworks of Apple that the headers import.
void project_headers_finish(ProjectHeaders *project);
void project_headers_free(ProjectHeaders *project);
// Whether the file is one that the project can answer for.
bool project_headers_cover(const ProjectHeaders *project, const char *path);
Language *project_headers_language(const ProjectHeaders *project, const char *path);
// Unknown too if the header has changed since.
HeaderAnswer project_header_at(const ProjectHeaders *project, const char *path, FileStamp stamp);
// The header that an import means that isn't beside the one that has it. For Name/Header.h in <> it is whether that
// fails in C, as for the frameworks of Apple.
HeaderAnswer project_header_named(const ProjectHeaders *project, Import import);
// Which of the paths is the first with the name, or else the first after it.
size_t first_named(const ProjectHeaders *project, const char *name);
// How much of the path is the folder that the #include counts from, or 0 if it doesn't mean this file.
size_t included_from(const char *path, const char *include);
// Whether a folder has a string.h of its own or the like, which must not hide the one of the system.
bool project_hides_system(const ProjectHeaders *project, const char *folder, size_t length);
