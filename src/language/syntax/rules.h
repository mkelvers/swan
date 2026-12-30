#pragma once

#include "languages.h"
#include "syntax.h"

#include <tree_sitter/api.h>

// The first two depend on how the name is written. Code is parsed again by itself, and a language name says in which
// language.
enum { CONSTANT_IF_UPPERCASE = KIND_COUNT, TYPE_IF_CAPITALIZED, CODE, LANGUAGE_NAME, NO_KIND };
// Loads the parser and the colour rules in the background, which takes up to 40 ms.
void prepare_ahead(Language *language);
// Loads them now if the background isn't done. Returns false if the language is broken or not installed.
bool prepare_language(Language *language);
// The tree is of the text from the base on.
bool conditions_hold(const TSQuery *rules, const TSQueryMatch *match, const Buffer *text, size_t base);
// What the code in a match is written in, ready to be used. Returns NULL if Swan can't colour it.
const Language *language_of_code(const Language *around, const TSQueryMatch *match, uint32_t capture,
                                 const Buffer *text, size_t base);
