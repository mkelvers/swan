#pragma once

#include "text/buffer.h"

typedef struct Syntax Syntax;
Syntax *syntax_open(const char *path, const Buffer *text);
void syntax_close(Syntax *syntax);
void syntax_update(Syntax *syntax, const Buffer *text);
