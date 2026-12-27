#pragma once

#include "view/note.h"

// Reads the Markdown that language servers commonly write, and adds what it says. What it doesn't know, such as a
// table, stays as it was written. The language is that of the code.
void add_markdown(Note *note, const char *text, Language *language);
