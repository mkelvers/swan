#pragma once

#include "language/syntax/languages.h"

// The caller frees what these three return.
char *uri_for(const char *path);
// NULL if the address isn't that of a file. Compare only paths, because servers escape different characters in an
// address.
char *path_in(const char *uri);
// Without a project, it is the file's own folder.
char *find_root(const Language *language, const char *path, bool *in_project);
