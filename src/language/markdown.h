#pragma once

#include "view/note.h"

// Reads the Markdown that language servers commonly write, and adds what it says. What it doesn't know, such as a
// table, stays as it was written. The path is of the file that the code belongs to.
void add_markdown(Note *note, const char *text, const char *path);
