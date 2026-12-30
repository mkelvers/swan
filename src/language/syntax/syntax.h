#pragma once

#include "editor/text/buffer.h"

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
// Gets every language ready in the background, before the first file needs one.
void syntax_prepare(void);
Syntax *syntax_open(const char *path, const Buffer *text);
void syntax_close(Syntax *syntax);
// Lets go of the text and does nothing else anymore. Then another thread can close it, which takes longer.
void syntax_let_go(Syntax *syntax);
void syntax_update(Syntax *syntax, const Buffer *text);
// Looks the colours up again, as the file can have code in a language that was just installed.
void syntax_language_installed(Syntax *syntax);
// For drawing, as it can still wait for the background.
Kind syntax_kind_at(Syntax *syntax, size_t offset);
// For what a key does. It is slower, so don't ask for many letters.
Kind syntax_kind_now(Syntax *syntax, size_t offset);
bool syntax_may_pair(Syntax *syntax, size_t offset, char open);
// Call this after each frame, so that what it showed keeps its colours, and the background parses what it lacked.
void syntax_frame_drawn(void);
