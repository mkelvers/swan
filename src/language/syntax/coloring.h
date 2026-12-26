#pragma once

#include "parsing.h"

// Puts what the rules say about this part of the text into syntax->matches, and returns how many there are.
size_t find_matches(Syntax *syntax, size_t start, size_t end);
void forget_blocks(Syntax *syntax);
