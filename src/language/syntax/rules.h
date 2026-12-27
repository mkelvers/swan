#pragma once

#include "languages.h"
#include "syntax.h"

#include <tree_sitter/api.h>

// The first two depend on how the name is written. Code is parsed again by itself, in the same language.
enum { CONSTANT_IF_UPPERCASE = KIND_COUNT, TYPE_IF_CAPITALIZED, CODE, NO_KIND };
// Loads the parser and the colour rules. This takes a few milliseconds, so each language does it once.
bool prepare_language(Language *language);
// The tree is of the text from the base on.
bool conditions_hold(const TSQuery *rules, const TSQueryMatch *match, const Buffer *text, size_t base);
