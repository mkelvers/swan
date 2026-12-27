#pragma once

#include "editor/text/buffer.h"
#include "languages.h"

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
// Returns NULL without a language, or if it doesn't work.
Syntax *syntax_open(Language *language, const Buffer *text);
// Takes the old one, which can be NULL. Its colours stay until the new ones are ready, so nothing flickers.
Syntax *syntax_replace(Syntax *old, Language *language, const Buffer *text);
void syntax_close(Syntax *syntax);
void syntax_update(Syntax *syntax, const Buffer *text);
Kind syntax_kind_at(Syntax *syntax, size_t offset);
bool syntax_may_pair(Syntax *syntax, size_t offset, char open);
