#pragma once

#include "editor.h"

// What closes an opening bracket or quote, or 0 for any other character.
char pairs_closing(char open);

// Inserts what the user typed. An opening bracket or quote also gets its partner,
// or wraps the selected text.
void pairs_type(Editor *editor, const char *text, size_t length);
