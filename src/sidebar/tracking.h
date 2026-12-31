#pragma once

#include "tree.h"

// Waits for Git, so call it in the background with a copy of the tree.
void track_rows(Tree *tree, const char *folder);
