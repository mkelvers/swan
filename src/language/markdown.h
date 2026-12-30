#pragma once

#include "view/note.h"

// What it doesn't know, such as a table, stays as it was written. The language of code is that of the file at `path`.
void add_markdown(Note *note, const char *text, const char *path);
