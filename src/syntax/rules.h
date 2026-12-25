#pragma once

#include "languages.h"
#include "syntax.h"

// Kinds that depend on how the name is written.
enum { CONSTANT_IF_UPPERCASE = KIND_COUNT, TYPE_IF_CAPITALIZED, NO_KIND };
// Loads the parser and the colour rules. This takes a few milliseconds, so each language does it once.
bool prepare_language(Language *language);
