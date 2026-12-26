#pragma once

#include "language/server/server.h"

// Selects the name at its definition, in a tab of its own if it is in another file. Going back leads to from.
void define_at(size_t offset, size_t from);
// For a definition that is known already.
void go_to_definition(size_t offset, const char *path, Position start, Position end);
void go_back(void);
void forget_visits(void);
void stop_defining(void);
