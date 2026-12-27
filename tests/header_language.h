#pragma once

#include "language/syntax/project_headers.h"

// What the project search says about a header that is all by itself.
static inline Language *header_language(const char *path, const char *text, size_t length) {
    ProjectHeaders *project = project_headers_new("/", true, &(char *){(char *)path}, 1);
    project_headers_add(project, path, (FileStamp){0}, text, length);
    project_headers_finish(project);
    Language *language = project_headers_language(project, path);
    project_headers_free(project);

    return language;
}
