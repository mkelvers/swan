#pragma once

#include "text/buffer.h"

typedef enum {
    KIND_TEXT,
    KIND_KEYWORD,
    KIND_STRING,
    KIND_COMMENT,
    KIND_NUMBER,
    KIND_FUNCTION,
    KIND_TYPE,
    KIND_CONSTANT,
    KIND_PUNCTUATION,
    KIND_COUNT,
} Kind;
typedef struct Syntax Syntax;
Syntax *syntax_open(const char *path, const Buffer *text);
void syntax_close(Syntax *syntax);
void syntax_update(Syntax *syntax, const Buffer *text);
Kind syntax_kind_at(Syntax *syntax, size_t offset);
bool syntax_in_string_or_comment(Syntax *syntax, size_t offset);
