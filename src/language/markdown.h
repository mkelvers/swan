#pragma once

#include "view/note.h"

// The language of code in the text is that of the file at `path`.
void add_markdown(Note *note, const char *text, const char *path);
