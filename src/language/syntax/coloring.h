#pragma once

#include "syntax.h"

// Puts what the rules say about this part of the text into syntax->matches, and returns how many there are. Code comes
// before what is in it.
size_t find_matches(Syntax *syntax, size_t start, size_t end);
void forget_blocks(Syntax *syntax);
// Only those that wait for code that wasn't parsed yet.
void forget_waiting_blocks(Syntax *syntax);
