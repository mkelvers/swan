#pragma once

#include "editor/find.h"

// Goes to the definition, in a tab of its own if it is in another file. Going back leads to from.
void define_at(size_t offset, size_t from);
void go_back(void);
void forget_visits(void);
// The name that was followed and its definition, as far as they are in the current tab.
const Match *marks(size_t *count);
void clear_marks(void);
void stop_defining(void);
