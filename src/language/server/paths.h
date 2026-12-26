#pragma once

#include "language/syntax/languages.h"

char *uri_for(const char *path);
// Returns NULL if the address isn't that of a file. Servers don't all escape the same characters, so only the paths can
// be compared.
char *path_in(const char *uri);
// The nearest folder with one of the language's project files, or else the folder that the file is in.
char *find_root(const Language *language, const char *path, bool *in_project);
