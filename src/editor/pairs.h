#pragma once

#include "editor.h"

char pairs_closing(char open);
void pairs_type(Editor *editor, const char *text, size_t length, bool may_add);
