#pragma once

#include "editor.h"

// The caller frees it.
char *copy_range(const Buffer *buffer, size_t start, size_t end);
void copy_text(Editor *editor, bool cut);
void paste_text(Editor *editor);
