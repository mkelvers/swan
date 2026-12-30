#pragma once

#include "language/syntax/languages.h"

char *uri_for(const char *path);
// Returns NULL if the address isn't that of a file. Servers don't all escape the same characters, so only the paths can
// be compared.
char *path_in(const char *uri);
// The nearest folder with a workspace file of the language, or else with a project file, or else the file's own folder.
char *find_root(const Language *language, const char *path, bool *in_project);
