#pragma once

#include "editor.h"

// What closes an opening bracket or quote, or 0 for any other character.
char pairs_closing(char open);

// Inserts what the user typed, closing brackets and quotes as they go.
void pairs_type(Editor *editor, const char *text, size_t length);
