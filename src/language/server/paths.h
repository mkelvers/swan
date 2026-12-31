#pragma once

#include "language/syntax/languages.h"

// The caller frees what these three return.
char *uri_for(const char *path);
// NULL if the address isn't that of a file. Compare only paths, because servers escape different characters in an
// address.
char *path_in(const char *uri);
// Keeps a link to the file itself, which is another file to clangd. NULL if the folder is gone. The caller frees it.
char *without_folder_links(const char *path);
char *find_root(const Language *language, const char *path, bool *in_project);
